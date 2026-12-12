#include "Resampler.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace libprojectM {
namespace HostKit {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kKaiserBeta = 8.6;
// Kaiser's estimate of the transition width for HalfTaps * 2 taps at ~86 dB, in cycles per
// sample of the lower rate: (A - 7.95) / (14.36 * N).
constexpr double kTransition = (86.0 - 7.95) / (14.36 * 2.0 * Resampler::HalfTaps);

/** Zeroth-order modified Bessel function of the first kind, by its power series. */
auto BesselI0(double x) -> double
{
    double sum = 1.0;
    double term = 1.0;
    const double quarterSquare = x * x / 4.0;
    for (int k = 1; k < 64; k++)
    {
        term *= quarterSquare / (static_cast<double>(k) * static_cast<double>(k));
        sum += term;
        if (term < sum * 1e-17)
        {
            break;
        }
    }
    return sum;
}

} // namespace

Resampler::Resampler(uint32_t inputRate, uint32_t outputRate)
    : m_inputRate(inputRate)
    , m_outputRate(outputRate)
    , m_bypass(inputRate == outputRate)
    , m_step(static_cast<double>(inputRate) / static_cast<double>(outputRate))
{
    if (m_bypass)
    {
        return;
    }

    // Everything below is in input samples. Downsampling stretches the kernel by the ratio.
    const double ratio = std::min(1.0, static_cast<double>(outputRate) / static_cast<double>(inputRate));
    m_halfTaps = static_cast<int>(std::ceil(HalfTaps / ratio));
    m_taps = 2 * m_halfTaps;
    m_cutoff = (0.5 - kTransition / 2.0) * ratio;

    m_table.assign(static_cast<size_t>(PhaseCount + 1) * static_cast<size_t>(m_taps), 0.0f);
    for (int phase = 0; phase <= PhaseCount; phase++)
    {
        const double fraction = static_cast<double>(phase) / PhaseCount;
        float* row = &m_table[static_cast<size_t>(phase) * static_cast<size_t>(m_taps)];
        double sum = 0.0;
        std::vector<double> values(static_cast<size_t>(m_taps));
        for (int tap = 0; tap < m_taps; tap++)
        {
            // Tap j weighs input sample floor(t) - halfTaps + 1 + j, at distance x from t.
            const double x = fraction + static_cast<double>(m_halfTaps - 1 - tap);
            values[static_cast<size_t>(tap)] = Coefficient(x);
            sum += values[static_cast<size_t>(tap)];
        }
        // Unity gain at DC for every phase.
        for (int tap = 0; tap < m_taps; tap++)
        {
            row[tap] = static_cast<float>(values[static_cast<size_t>(tap)] / sum);
        }
    }

    // History: the kernel's span plus one block.
    m_history.assign((static_cast<size_t>(m_taps) + MaxInputFrames + 2) * 2, 0.0f);
    // Start with half a kernel of silence before the first sample, so the output begins at
    // input time 0 instead of halfTaps samples in.
    m_historyFrames = static_cast<size_t>(m_halfTaps);
    m_position = static_cast<double>(m_halfTaps);
}

auto Resampler::Coefficient(double x) const -> double
{
    const double halfWidth = static_cast<double>(m_halfTaps);
    if (std::fabs(x) >= halfWidth)
    {
        return 0.0;
    }
    const double argument = 2.0 * m_cutoff * x;
    const double sinc = std::fabs(argument) < 1e-12 ? 1.0 : std::sin(kPi * argument) / (kPi * argument);
    const double normalized = x / halfWidth;
    const double window = BesselI0(kKaiserBeta * std::sqrt(std::max(0.0, 1.0 - normalized * normalized))) / BesselI0(kKaiserBeta);
    return 2.0 * m_cutoff * sinc * window;
}

auto Resampler::MaxOutputFrames() const -> size_t
{
    return static_cast<size_t>(std::ceil(static_cast<double>(MaxInputFrames) / m_step)) + 2;
}

auto Resampler::Ratio() const -> double
{
    return 1.0 / m_step;
}

auto Resampler::LatencyFrames() const -> double
{
    return 0.0; // The leading silence aligns output time 0 with input time 0.
}

auto Resampler::Process(const float* input, size_t frames, float* output) -> size_t
{
    frames = std::min(frames, MaxInputFrames);
    if (m_bypass)
    {
        std::memcpy(output, input, frames * 2 * sizeof(float));
        return frames;
    }

    std::memcpy(&m_history[m_historyFrames * 2], input, frames * 2 * sizeof(float));
    m_historyFrames += frames;

    size_t written = 0;
    const auto taps = static_cast<size_t>(m_taps);
    while (true)
    {
        const double floorPosition = std::floor(m_position);
        const auto base = static_cast<std::int64_t>(floorPosition) - m_halfTaps + 1;
        // The last tap reads sample base + taps - 1, which must have arrived.
        if (base + static_cast<std::int64_t>(taps) > static_cast<std::int64_t>(m_historyFrames))
        {
            break;
        }

        const double phase = (m_position - floorPosition) * PhaseCount;
        const auto row = std::min(static_cast<int>(phase), PhaseCount - 1);
        const auto blend = static_cast<float>(phase - row);
        const float* lower = &m_table[static_cast<size_t>(row) * taps];
        const float* upper = lower + taps;
        const float* samples = &m_history[static_cast<size_t>(base) * 2];

        float left = 0.0f;
        float right = 0.0f;
        for (size_t tap = 0; tap < taps; tap++)
        {
            const float coefficient = lower[tap] + blend * (upper[tap] - lower[tap]);
            left += coefficient * samples[tap * 2];
            right += coefficient * samples[tap * 2 + 1];
        }
        output[written * 2] = left;
        output[written * 2 + 1] = right;
        written++;
        m_position += m_step;
    }

    // Drop the input no future output can reach.
    const auto keepFrom = static_cast<std::int64_t>(std::floor(m_position)) - m_halfTaps + 1;
    if (keepFrom > 0)
    {
        const auto drop = std::min(static_cast<size_t>(keepFrom), m_historyFrames);
        std::memmove(m_history.data(), &m_history[drop * 2], (m_historyFrames - drop) * 2 * sizeof(float));
        m_historyFrames -= drop;
        m_position -= static_cast<double>(drop);
    }
    return written;
}

} // namespace HostKit
} // namespace libprojectM
