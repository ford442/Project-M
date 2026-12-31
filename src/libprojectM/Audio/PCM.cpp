#include "Audio/PCM.hpp"

#ifdef PRJM_ENABLE_OPENMP
#include <omp.h>
#endif
#include <algorithm>
#include <cmath>
#include <mutex>

namespace libprojectM {
namespace Audio {

namespace {

/**
 * @brief Replaces NaN and infinite samples with silence and limits all others.
 *
 * The loudness averages would never recover from a single NaN or infinite value. Very large samples also become
 * infinite in the spectrum analyzer. Normal samples are in a range of -1 to 1, so the limit leaves enough headroom.
 *
 * @param sample The normalized sample.
 * @return A sample that is safe to use for further calculations.
 */
auto SafeSample(float sample) -> float
{
    constexpr float limit{10.0f};
    return std::isfinite(sample) ? std::min(std::max(sample, -limit), limit) : 0.0f;
}

} // namespace

template<
    int signalAmplitude,
    int signalOffset,
    typename SampleType>
void PCM::AddToBuffer(
    SampleType const* const samples,
    uint32_t channels,
    size_t const sampleCount)
{
    if (channels == 0 || sampleCount == 0)
    {
        return;
    }

    std::lock_guard<std::mutex> lock(m_pcmMutex);
    // Read under the lock: two producers reading it first would both write from the same start.
    size_t const writeStart = m_start.load(std::memory_order_relaxed);
    for (size_t i = 0; i < sampleCount; i++)
    {
        size_t const bufferOffset = (writeStart + i) % AudioBufferSamples;
        m_inputBufferL[bufferOffset] = 128.0f * SafeSample((static_cast<float>(samples[0 + i * channels]) - float(signalOffset)) / float(signalAmplitude));
        if (channels > 1)
        {
            m_inputBufferR[bufferOffset] = 128.0f * SafeSample((static_cast<float>(samples[1 + i * channels]) - float(signalOffset)) / float(signalAmplitude));
        }
        else
        {
            m_inputBufferR[bufferOffset] = m_inputBufferL[bufferOffset];
        }
        m_rhythmRing[(m_rhythmWritten + i) % RhythmRingSamples] = (m_inputBufferL[bufferOffset] + m_inputBufferR[bufferOffset]) * (0.5f / 128.0f);
    }
    m_rhythmWritten += sampleCount;
    // Release fence ensures all buffer writes are visible before the updated index is published to readers.
    m_start.store((writeStart + sampleCount) % AudioBufferSamples, std::memory_order_release);
}

void PCM::Add(float const* const samples, uint32_t channels, size_t const count)
{
    AddToBuffer<1, 0>(samples, channels, count);
}
void PCM::Add(uint8_t const* const samples, uint32_t channels, size_t const count)
{
    AddToBuffer<128, 128>(samples, channels, count);
}
void PCM::Add(int16_t const* const samples, uint32_t channels, size_t const count)
{
    AddToBuffer<32768, 0>(samples, channels, count);
}

void PCM::UpdateFrameAudioData(double secondsSinceLastFrame, uint32_t frame)
{
    // 1. Copy audio data from input buffer (lock to prevent tearing with audio thread writes)
    {
        std::lock_guard<std::mutex> lock(m_pcmMutex);
        CopyNewWaveformData(m_inputBufferL, m_waveformL);
        CopyNewWaveformData(m_inputBufferR, m_waveformR);
    }

    // 2. Update spectrum analyzer data for both channels
    UpdateSpectrum(m_waveformL, m_spectrumL);
    UpdateSpectrum(m_waveformR, m_spectrumR);

    // Beat detection should reflect both channels; average L+R into a mono spectrum.
    SpectrumBuffer monoSpectrum{};
    for (size_t sample = 0; sample < SpectrumSamples; sample++)
    {
        monoSpectrum[sample] = 0.5f * (m_spectrumL[sample] + m_spectrumR[sample]);
    }

    // 3. Align waveforms
    m_alignL.Align(m_waveformL);
    m_alignR.Align(m_waveformR);

    // 4. Update beat detection values
    m_bass.Update(monoSpectrum, secondsSinceLastFrame, frame);
    m_middles.Update(monoSpectrum, secondsSinceLastFrame, frame);
    m_treble.Update(monoSpectrum, secondsSinceLastFrame, frame);
}

void PCM::UpdateRhythmAnalysis(double secondsSinceLastFrame)
{
    {
        std::lock_guard<std::mutex> lock(m_pcmMutex);
        // If the producer lapped the ring, only its latest contents are still there.
        m_rhythmRead = std::max(m_rhythmRead, m_rhythmWritten > RhythmRingSamples ? m_rhythmWritten - RhythmRingSamples : 0);
        m_rhythmSamples.resize(static_cast<size_t>(m_rhythmWritten - m_rhythmRead));
        for (size_t i = 0; i < m_rhythmSamples.size(); i++)
        {
            m_rhythmSamples[i] = m_rhythmRing[(m_rhythmRead + i) % RhythmRingSamples];
        }
        m_rhythmRead = m_rhythmWritten;
    }
    m_rhythm.Update(m_rhythmSamples.data(), m_rhythmSamples.size(), secondsSinceLastFrame);
}

void PCM::SetRhythmHint(float bpm)
{
    m_rhythm.SetTempoHint(bpm);
}

auto PCM::RhythmHint() const -> float
{
    return m_rhythm.TempoHint();
}

void PCM::SetRhythmTransport(const RhythmAnalyzer::Transport& transport)
{
    m_rhythm.SetTransport(transport);
}

void PCM::ClearRhythmTransport()
{
    m_rhythm.ClearTransport();
}

auto PCM::HasRhythmTransport() const -> bool
{
    return m_rhythm.HasTransport();
}

void PCM::SetRhythmLatency(double seconds)
{
    m_rhythm.SetOutputLatency(seconds);
}

auto PCM::RhythmLatency() const -> double
{
    return m_rhythm.OutputLatency();
}

auto PCM::GetFrameAudioData() const -> FrameAudioData
{
    FrameAudioData data{};

    std::copy(m_waveformL.begin(), m_waveformL.begin() + WaveformSamples, data.waveformLeft.begin());
    std::copy(m_waveformR.begin(), m_waveformR.begin() + WaveformSamples, data.waveformRight.begin());
    std::copy(m_spectrumL.begin(), m_spectrumL.begin() + SpectrumSamples, data.spectrumLeft.begin());
    std::copy(m_spectrumR.begin(), m_spectrumR.begin() + SpectrumSamples, data.spectrumRight.begin());

    data.bass = m_bass.CurrentRelative();
    data.mid = m_middles.CurrentRelative();
    data.treb = m_treble.CurrentRelative();

    data.bassAtt = m_bass.AverageRelative();
    data.midAtt = m_middles.AverageRelative();
    data.trebAtt = m_treble.AverageRelative();

    data.vol = (data.bass + data.mid + data.treb) * 0.333f;
    data.volAtt = (data.bassAtt + data.midAtt + data.trebAtt) * 0.333f;

    data.rhythm = m_rhythm.Info();

    return data;
}

void PCM::UpdateSpectrum(const WaveformBuffer& waveformData, SpectrumBuffer& spectrumData)
{
    // Members, not locals: this runs for both channels every frame.
    auto& waveformSamples = m_fftInput;
    auto& spectrumValues = m_fftOutput;
    waveformSamples.resize(AudioBufferSamples);

    size_t oldI{0};
    for (size_t i = 0; i < AudioBufferSamples; i++)
    {
        // Damp the input into the FFT a bit, to reduce high-frequency noise:
        waveformSamples[i] = 0.5f * (waveformData[i] + waveformData[oldI]);
        oldI = i;
    }

    m_fft.TimeToFrequencyDomain(waveformSamples, spectrumValues);

    std::copy(spectrumValues.begin(), spectrumValues.begin() + std::min(spectrumValues.size(), spectrumData.size()), spectrumData.begin());
}

void PCM::CopyNewWaveformData(const WaveformBuffer& source, WaveformBuffer& destination)
{
    // Acquire fence pairs with the release store in AddToBuffer, ensuring we see completed writes.
    auto const bufferStartIndex = m_start.load(std::memory_order_acquire);

    // Split the circular read into at most two contiguous ranges at the wrap
    // point, instead of computing "% AudioBufferSamples" for every element.
    // This lets the compiler/runtime use memcpy/memmove (and autovectorize
    // on wasm SIMD builds) instead of a scalar, modulo-bound loop.
    size_t const samplesToEnd = AudioBufferSamples - bufferStartIndex;
    if (samplesToEnd >= AudioBufferSamples)
    {
        std::copy(source.begin(), source.end(), destination.begin());
    }
    else
    {
        std::copy(source.begin() + bufferStartIndex, source.end(), destination.begin());
        std::copy(source.begin(), source.begin() + bufferStartIndex, destination.begin() + samplesToEnd);
    }
}


} // namespace Audio
} // namespace libprojectM
