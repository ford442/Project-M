#include "AudioTextures.hpp"

#include <Renderer/Texture.hpp>
#include <Renderer/TextureManager.hpp>

#include <Utils.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace libprojectM {
namespace MilkdropPreset {

namespace {

/// The magnitude between two FFT bins, linearly interpolated: the low end of the log axis is finer than a bin.
auto MagnitudeAt(const std::vector<float>& magnitudes, float bin) -> float
{
    auto const last = static_cast<float>(magnitudes.size() - 1);
    bin = std::clamp(bin, 0.0f, last);
    auto const lower = static_cast<size_t>(bin);
    auto const upper = std::min(lower + 1, magnitudes.size() - 1);
    auto const fraction = bin - static_cast<float>(lower);
    return magnitudes[lower] + (magnitudes[upper] - magnitudes[lower]) * fraction;
}

/// The FFT bin at the left edge of texel @a texel: 1 (1/1024 of the sample rate) to Width (the Nyquist frequency), log-spaced.
auto BinAtTexelEdge(int texel) -> float
{
    return std::pow(static_cast<float>(AudioTextures::Width), static_cast<float>(texel) / static_cast<float>(AudioTextures::Width));
}

} // namespace

AudioTextures::AudioTextures()
    : m_fftInput(Audio::WaveformSamples)
    , m_levels(Width)
    , m_smoothed(Width)
{
    for (int kind = 0; kind < KindCount; kind++)
    {
        m_slots.at(kind).image.assign(static_cast<size_t>(Width) * static_cast<size_t>(Rows(static_cast<Kind>(kind))), 0.0f);
    }
}

AudioTextures::~AudioTextures() = default;

auto AudioTextures::Find(const std::string& samplerName) -> std::optional<Kind>
{
    // "pm_fft" itself reads as the prefix "pm" plus "fft" to the texture manager; check it first.
    auto const lower = Utils::ToLower(samplerName);
    auto const unqualified = Utils::ToLower(Renderer::TextureManager::UnqualifiedTextureName(samplerName));
    for (int kind = 0; kind < KindCount; kind++)
    {
        auto const name = Name(static_cast<Kind>(kind));
        if (lower == name || unqualified == name)
        {
            return static_cast<Kind>(kind);
        }
    }
    return std::nullopt;
}

auto AudioTextures::Name(Kind kind) -> std::string_view
{
    // A switch, not a table: a table of string_views is relocated data, which reads as a writable static.
    switch (kind)
    {
        case Kind::Fft:
            return "pm_fft";
        case Kind::Wave:
            return "pm_wave";
        case Kind::History:
            return "pm_history";
    }
    return {};
}

auto AudioTextures::Rows(Kind kind) -> int
{
    return kind == Kind::History ? HistoryRows : 2;
}

auto AudioTextures::SlotOf(Kind kind) -> Slot&
{
    return m_slots.at(static_cast<size_t>(kind));
}

auto AudioTextures::SlotOf(Kind kind) const -> const Slot&
{
    return m_slots.at(static_cast<size_t>(kind));
}

auto AudioTextures::Descriptor(const std::string& samplerName, Renderer::TextureManager& textureManager) -> Renderer::TextureSamplerDescriptor
{
    auto const kind = Find(samplerName).value_or(Kind::Fft);
    auto& slot = SlotOf(kind);
    const std::string name(Name(kind));
    if (!slot.texture)
    {
        slot.texture = std::make_shared<Renderer::Texture>(name, slot.image.data(), Renderer::Device::TextureTarget::Texture2D,
                                                           int{Width}, Rows(kind), 0, Renderer::Device::TextureFormat::R16F, false);
    }

    // Unprefixed: bilinear and clamped, so the treble end does not filter into the bass end.
    auto const sampler = Utils::ToLower(samplerName) == name ? textureManager.GetSampler("fc_" + name)
                                                             : textureManager.GetSampler(samplerName);
    return {slot.texture, sampler, samplerName, name};
}

auto AudioTextures::Referenced(Kind kind) const -> bool
{
    // This object holds one reference; every loaded shader descriptor that samples it holds another.
    const auto& texture = SlotOf(kind).texture;
    return texture && texture.use_count() > 1;
}

auto AudioTextures::Image(Kind kind) const -> const std::vector<float>&
{
    return SlotOf(kind).image;
}

auto AudioTextures::Level(float magnitude) -> float
{
    constexpr float tiny{1e-20f};
    auto const decibels = 20.0f * std::log10(std::max(magnitude / FullScaleMagnitude, tiny));
    return std::clamp((decibels - MinDecibels) / (MaxDecibels - MinDecibels), 0.0f, 1.0f);
}

void AudioTextures::Update(const Audio::FrameAudioData& audio, double secondsSinceLastFrame)
{
    const bool fft = Referenced(Kind::Fft);
    const bool wave = Referenced(Kind::Wave);
    const bool history = Referenced(Kind::History);

    if (fft || history)
    {
        ComputeSpectrum(audio);
    }

    if (fft)
    {
        auto& slot = SlotOf(Kind::Fft);
        if (!slot.referencedLastFrame || !m_smoothedValid)
        {
            m_smoothed = m_levels;
        }
        else
        {
            auto const seconds = std::clamp(secondsSinceLastFrame, 0.0, 1.0);
            auto const keep = static_cast<float>(std::exp(-seconds / static_cast<double>(SmoothingSeconds)));
            for (int texel = 0; texel < Width; texel++)
            {
                m_smoothed[texel] = m_levels[texel] + (m_smoothed[texel] - m_levels[texel]) * keep;
            }
        }
        m_smoothedValid = true;
        std::copy(m_levels.begin(), m_levels.end(), slot.image.begin());
        std::copy(m_smoothed.begin(), m_smoothed.end(), slot.image.begin() + Width);
        slot.texture->Write(slot.image.data());
    }
    else
    {
        m_smoothedValid = false;
    }

    if (history)
    {
        auto& slot = SlotOf(Kind::History);
        if (!slot.referencedLastFrame)
        {
            // Rows from before the gap would show a spectrogram of some other moment.
            std::fill(slot.image.begin(), slot.image.end(), 0.0f);
        }
        // Newest first: every row moves down one, this frame's spectrum is row 0.
        std::memmove(slot.image.data() + Width, slot.image.data(), sizeof(float) * static_cast<size_t>(Width) * (HistoryRows - 1));
        std::copy(m_levels.begin(), m_levels.end(), slot.image.begin());
        slot.texture->Write(slot.image.data());
    }

    if (wave)
    {
        ComputeWave(audio);
        auto& slot = SlotOf(Kind::Wave);
        slot.texture->Write(slot.image.data());
    }

    SlotOf(Kind::Fft).referencedLastFrame = fft;
    SlotOf(Kind::Wave).referencedLastFrame = wave;
    SlotOf(Kind::History).referencedLastFrame = history;
}

void AudioTextures::ComputeSpectrum(const Audio::FrameAudioData& audio)
{
    // Mono, without the DC offset (the Hann window would leak it into the lowest texels).
    float mean{0.0f};
    for (size_t sample = 0; sample < Audio::WaveformSamples; sample++)
    {
        m_fftInput[sample] = 0.5f * (audio.waveformLeft[sample] + audio.waveformRight[sample]);
        mean += m_fftInput[sample];
    }
    mean /= static_cast<float>(Audio::WaveformSamples);
    for (auto& sample : m_fftInput)
    {
        sample -= mean;
    }

    m_fft.TimeToFrequencyDomain(m_fftInput, m_fftOutput);
    if (m_fftOutput.size() != static_cast<size_t>(Width))
    {
        std::fill(m_levels.begin(), m_levels.end(), 0.0f);
        return;
    }

    // Log frequency: each texel takes the loudest bin it covers, or the interpolated magnitude where
    // it covers less than one bin, so a sine shows at its full level wherever it falls.
    float left = BinAtTexelEdge(0);
    for (int texel = 0; texel < Width; texel++)
    {
        auto const right = BinAtTexelEdge(texel + 1);
        float magnitude = std::max(MagnitudeAt(m_fftOutput, left), MagnitudeAt(m_fftOutput, std::min(right, static_cast<float>(Width - 1))));
        for (auto bin = static_cast<int>(std::ceil(left)); static_cast<float>(bin) < right && bin < Width; bin++)
        {
            magnitude = std::max(magnitude, m_fftOutput[bin]);
        }
        m_levels[texel] = Level(magnitude);
        left = right;
    }
}

void AudioTextures::ComputeWave(const Audio::FrameAudioData& audio)
{
    // The frame's samples stretched over the row (linear interpolation), scaled from PCM's ±128 to ±1.
    auto& image = SlotOf(Kind::Wave).image;
    constexpr float scale{1.0f / 128.0f};
    constexpr float step{static_cast<float>(Audio::WaveformSamples - 1) / static_cast<float>(Width - 1)};
    for (int texel = 0; texel < Width; texel++)
    {
        auto const position = static_cast<float>(texel) * step;
        auto const lower = std::min(static_cast<size_t>(position), static_cast<size_t>(Audio::WaveformSamples - 1));
        auto const upper = std::min(lower + 1, static_cast<size_t>(Audio::WaveformSamples - 1));
        auto const fraction = position - static_cast<float>(lower);
        image[texel] = scale * (audio.waveformLeft[lower] + (audio.waveformLeft[upper] - audio.waveformLeft[lower]) * fraction);
        image[Width + texel] = scale * (audio.waveformRight[lower] + (audio.waveformRight[upper] - audio.waveformRight[lower]) * fraction);
    }
}

} // namespace MilkdropPreset
} // namespace libprojectM
