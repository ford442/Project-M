/**
 * @file AudioTextures.hpp
 * @brief The audio as textures for Milkdrop+ presets (#398 phase 1): sampler_pm_fft, sampler_pm_wave, sampler_pm_history.
 *
 * A preset with <tt>audio_tex=1</tt> in its <tt>[pm_ext]</tt> section samples the spectrum and the
 * waveform directly instead of deriving bands from bass/mid/treb. The textures belong to the engine
 * (one set per ProjectM instance, shared by every preset it renders) and are computed and uploaded
 * only while a loaded preset shader holds one. Layout and value ranges: docs/MILK_PRESET_GUIDE.md "The [pm_ext] section".
 */
#pragma once

#include <Audio/FrameAudioData.hpp>
#include <Audio/MilkdropFFT.hpp>

#include <Renderer/TextureSamplerDescriptor.hpp>

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace libprojectM {

namespace Renderer {
class Texture;
class TextureManager;
} // namespace Renderer

namespace MilkdropPreset {

class AudioTextures
{
public:
    enum class Kind : uint8_t
    {
        Fft,     //!< pm_fft: Width x 2. Row 0 this frame's spectrum, row 1 the same smoothed.
        Wave,    //!< pm_wave: Width x 2. Row 0 the left channel, row 1 the right.
        History, //!< pm_history: Width x HistoryRows. Row 0 this frame's spectrum, row N the one N frames ago.
    };

    static constexpr int KindCount{3};
    static constexpr int Width{512};                  //!< Texels per row in every audio texture.
    static constexpr int HistoryRows{128};            //!< Spectra pm_history keeps: about 2 s at 60 fps.
    static constexpr float MinDecibels{-80.0f};       //!< Spectrum level 0: 80 dB below a full-scale sine.
    static constexpr float MaxDecibels{-10.0f};       //!< Spectrum level 1: 10 dB below a full-scale sine.
    static constexpr float SmoothingSeconds{0.0747f}; //!< Row 1 of pm_fft: exponential smoothing, 0.8 per frame at 60 fps.

    AudioTextures();
    ~AudioTextures();

    AudioTextures(const AudioTextures&) = delete;
    auto operator=(const AudioTextures&) -> AudioTextures& = delete;
    AudioTextures(AudioTextures&&) = delete;
    auto operator=(AudioTextures&&) -> AudioTextures& = delete;

    /**
     * @brief Which audio texture a sampler or texsize name means, in a preset with audio_tex=1.
     * @param samplerName The name without "sampler_"/"texsize_": "pm_fft", or with a filter/wrap prefix, "pc_pm_fft".
     * @return The texture, or nullopt for any other name.
     */
    static auto Find(const std::string& samplerName) -> std::optional<Kind>;

    /**
     * @brief The texture's name in shaders without "sampler_", e.g. "pm_fft"; texsize_pm_fft is its size.
     */
    static auto Name(Kind kind) -> std::string_view;

    /**
     * @brief Rows of a texture: 2, or HistoryRows.
     */
    static auto Rows(Kind kind) -> int;

    /**
     * @brief A descriptor for a sampler name Find() recognized, its texture created on first use.
     *
     * Unprefixed names sample with bilinear filtering and clamped edges ("fc"); a prefix picks the
     * modes as for any Milkdrop texture. Call on the render thread: the first call creates the texture.
     *
     * @param samplerName The name as the shader spells it, without "sampler_".
     * @param textureManager Provides the sampler objects.
     * @return The descriptor; its texsize uniform is texsize_ + Name().
     */
    auto Descriptor(const std::string& samplerName, Renderer::TextureManager& textureManager) -> Renderer::TextureSamplerDescriptor;

    /**
     * @brief Computes this frame's rows of every texture a loaded preset shader holds, and uploads them.
     *
     * Call once per frame, before the presets render. Textures no shader holds cost nothing. A texture
     * held again after a frame without it starts over: pm_history is cleared, pm_fft's smoothing restarts.
     *
     * @param audio This frame's audio.
     * @param secondsSinceLastFrame The frame time, for the smoothing.
     */
    void Update(const Audio::FrameAudioData& audio, double secondsSinceLastFrame);

    /**
     * @brief Whether a loaded preset shader holds the texture (it is then updated every frame).
     */
    [[nodiscard]] auto Referenced(Kind kind) const -> bool;

    /**
     * @brief The texture's image as last uploaded: Width * Rows() floats, row 0 first.
     */
    [[nodiscard]] auto Image(Kind kind) const -> const std::vector<float>&;

    /**
     * @brief Turns a spectrum magnitude (the FFT of a frame, scaled like PCM's ±128 samples, Hann window)
     *        into the 0..1 level the textures hold.
     */
    static auto Level(float magnitude) -> float;

    /**
     * @brief The magnitude of a full-scale sine centered on a bin: 0 dB.
     */
    static constexpr float FullScaleMagnitude{128.0f * 0.5f * static_cast<float>(Audio::WaveformSamples) * 0.5f};

private:
    struct Slot {
        std::shared_ptr<Renderer::Texture> texture; //!< Created by the first Descriptor() call.
        std::vector<float> image;                   //!< Width * Rows() floats.
        bool referencedLastFrame{false};            //!< Held at the previous Update().
    };

    void ComputeSpectrum(const Audio::FrameAudioData& audio);
    void ComputeWave(const Audio::FrameAudioData& audio);
    auto SlotOf(Kind kind) -> Slot&;
    [[nodiscard]] auto SlotOf(Kind kind) const -> const Slot&;

    std::array<Slot, KindCount> m_slots;
    Audio::MilkdropFFT m_fft{Audio::WaveformSamples, Width, false}; //!< Unequalized, Hann window.
    std::vector<float> m_fftInput;                                  //!< Mono, mean removed.
    std::vector<float> m_fftOutput;                                 //!< Width magnitudes, bin k at k/1024 of the sample rate.
    std::vector<float> m_levels;                                    //!< This frame's log-frequency levels, Width.
    std::vector<float> m_smoothed;                                  //!< pm_fft row 1.
    bool m_smoothedValid{false};                                    //!< m_smoothed holds the previous frame's levels.
};

} // namespace MilkdropPreset
} // namespace libprojectM
