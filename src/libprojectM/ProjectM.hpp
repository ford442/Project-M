/*
 * projectM -- Milkdrop-esque visualisation SDK
 * Copyright (C)2003-2007 projectM Team
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 * See 'LICENSE.txt' included within this release
 *
 */
#pragma once

#include <projectM-4/projectM_cxx_export.h>

#include <Renderer/FrameReadbackInfo.hpp>
#include <Renderer/RenderContext.hpp>
#include <Renderer/TextureTypes.hpp>

#include <Audio/PCM.hpp>

#include <cstdint>
#include <istream>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace libprojectM {

namespace Renderer {
class CopyTexture;
class FlashLimiter;
class FrameReadback;
class PresetTransition;
class Renderer;
class TextureManager;
class ShaderCache;
class UniformRingBuffer;
class RenderGraph;
class TransitionShaderManager;
namespace Device {
class IRenderDevice;
} // namespace Device
} // namespace Renderer

namespace UserSprites {
class SpriteManager;
} // namespace UserSprites

namespace MilkdropPreset {
class AudioTextures;
} // namespace MilkdropPreset

class EngineContext;
class Preset;
struct PresetExtensionStats;
struct PresetFeedbackStats;
class PresetFactoryManager;
class PresetPrepareJob;
struct PresetPrepareContext;
class PresetSwitchScheduler;
class TimeKeeper;

class PROJECTM_CXX_EXPORT ProjectM
{
public:
    /**
     * @brief When a preset switch is requested. Values match projectm_preset_switch_policy.
     */
    enum class PresetSwitchPolicy : int
    {
        Timer = 0,  //!< After the preset duration.
        Bars = 1,   //!< On the downbeat that completes the configured number of bars.
        Section = 2 //!< On the first downbeat after a detected section change.
    };

    ProjectM();

    /**
     * @brief An engine with its own deterministic seed from the start (SetSeed() before
     *        anything is drawn), or with nullopt one that follows the process default.
     *
     * Construction already draws (transition shaders, the idle preset), so a seed set with
     * SetSeed() afterwards does not reach those.
     */
    explicit ProjectM(std::optional<uint32_t> seed);

    /**
     * @brief An engine that renders with @a device instead of the current GL context.
     */
    ProjectM(std::optional<uint32_t> seed, std::unique_ptr<Renderer::Device::IRenderDevice> device);

    ProjectM(const ProjectM& other) = delete;
    ProjectM(ProjectM&& other) noexcept = delete;
    auto operator=(const ProjectM& other) -> ProjectM& = delete;
    auto operator=(ProjectM&& other) noexcept -> ProjectM& = delete;

    virtual ~ProjectM();

    /**
     * @brief Callback for notifying the integrating app that projectM wants to switch to a new preset.
     *
     * It is safe to call LoadPreset() from inside the callback. The app can decide when to actually
     * call the function or even ignore the request completely.
     *
     * @param isHardCut True if the switch event was caused by a hard cut, false if it is a soft cut.
     */
    virtual void PresetSwitchRequestedEvent(bool isHardCut) const;

    /**
     * @brief Callback for notifying the integrating app that the requested preset file couldn't be loaded.
     * @param presetFilename The filename of the preset that failed to load. Empty if loaded from a stream.
     * @param message The error message with the failure reason.
     */
    virtual void PresetSwitchFailedEvent(const std::string& presetFilename, const std::string& message) const;

    /**
     * @brief Loads the given preset file and performs a smooth or immediate transition.
     * @param presetFilename The preset filename to load.
     * @param smoothTransition If set to true, old and new presets will be blended over smoothly.
     *                         If set to false, the new preset will be rendered immediately.
     */
    void LoadPresetFile(const std::string& presetFilename, bool smoothTransition);

    /**
     * @brief Loads the given preset data and performs a smooth or immediate transition.
     *
     * This function assumes the data to be in Milkdrop format.
     *
     * @param presetData The preset data stream to load from.
     * @param smoothTransition If set to true, old and new presets will be blended over smoothly.
     *                         If set to false, the new preset will be rendered immediately.
     */
    void LoadPresetData(std::istream& presetData, bool smoothTransition);

    /**
     * @brief Starts loading a preset file in steps, so the CPU-heavy part can run on another thread.
     *
     * Call on the render thread. Run the returned job's PresetPrepareJob::Run() on any thread (it
     * reads and parses the file and transpiles the preset shaders, and touches neither GL nor this
     * instance), then pass it to LoadPreparedPreset() on the render thread. The current preset keeps
     * rendering in the meantime. Equivalent to LoadPresetFile() once loaded.
     *
     * @param presetFilename The preset filename or URL to load.
     * @return The job.
     */
    auto BeginPreparePresetFile(const std::string& presetFilename) -> std::unique_ptr<PresetPrepareJob>;

    /**
     * @brief Like BeginPreparePresetFile(), with the file's bytes already read by the caller.
     *
     * The preparation parses @a fileContents instead of opening the file. Filename, preset name
     * and error messages are those of loading the file.
     * @param presetFilename The preset filename.
     * @param fileContents The file's contents.
     * @return The job.
     */
    auto BeginPreparePresetFile(const std::string& presetFilename, std::string fileContents) -> std::unique_ptr<PresetPrepareJob>;

    /**
     * @brief Starts loading preset data in steps. See BeginPreparePresetFile().
     * @param presetData The preset data, in Milkdrop format.
     * @return The job.
     */
    auto BeginPreparePresetData(std::string presetData) -> std::unique_ptr<PresetPrepareJob>;

    /**
     * @brief Finishes a load started with BeginPreparePresetFile() / BeginPreparePresetData().
     *
     * Call on the render thread. Runs the job first if nobody has. On success the new preset is
     * initialized and blended in exactly as LoadPresetFile() would; on failure the preset switch
     * failed event is raised with the job's error and the current preset stays.
     *
     * @param job The job. Consumed.
     * @param smoothTransition If set to true, old and new presets will be blended over smoothly.
     *                         If set to false, the new preset will be rendered immediately.
     */
    void LoadPreparedPreset(std::unique_ptr<PresetPrepareJob> job, bool smoothTransition);

    /**
     * @brief Completes a preset switch that is waiting for its shader programs to link, if they have.
     *
     * With KHR_parallel_shader_compile, LoadPreparedPreset() starts the new preset's shader links
     * without waiting for them and the current preset keeps rendering; the switch happens once
     * the driver reports them complete. RenderFrame() calls this on every frame; call it from the
     * render thread to make progress without rendering.
     *
     * @return True if a switch is still waiting afterwards.
     */
    auto PollPendingPreset() -> bool;

    /**
     * @brief Enables or disables linking prepared presets' shaders in the background.
     *
     * Enabled by default; it only takes effect if the GL context supports
     * KHR_parallel_shader_compile. When disabled, LoadPreparedPreset() waits for the links.
     * @param enabled Whether to use parallel shader compilation.
     */
    void SetParallelShaderCompile(bool enabled);

    /**
     * @brief Whether prepared presets' shaders are linked in the background, i.e. enabled and supported.
     */
    auto ParallelShaderCompile() const -> bool;

    void SetWindowSize(uint32_t width, uint32_t height);

    /**
     * @brief Sets the texture paths used to find images for presets.
     *
     * Setting new texture paths will clear the texture manager cache and reload textures.
     * This can cause lags in rendering.
     *
     * @param texturePaths A list of paths projectM will look for texture images, in order.
     */
    void SetTexturePaths(std::vector<std::string> texturePaths);

    void ResetTextures();

    /**
     * @brief Sets a callback function for loading textures from non-filesystem sources.
     * @param callback The callback function, or nullptr to disable.
     */
    void SetTextureLoadCallback(Renderer::TextureLoadCallback callback);

    /**
     * @brief Re-reads a texture loaded from a file and updates it in place.
     * @see Renderer::TextureManager::ReloadTexture()
     * @param name The texture's file base name, without extension.
     * @return true if a loaded texture was updated.
     */
    auto ReloadTexture(const std::string& name) -> bool;

    /**
     * @brief Creates or resizes a host-fed texture presets sample by name.
     * @see Renderer::TextureManager::RegisterLiveTexture()
     */
    auto RegisterLiveTexture(const std::string& name, int width, int height) -> bool;

    /**
     * @brief Uploads a new RGBA8 frame into a live texture.
     * @see Renderer::TextureManager::UpdateLiveTexture()
     */
    auto UpdateLiveTexture(const std::string& name, const void* rgba, size_t bytes) -> bool;

    /**
     * @brief Removes a live texture.
     * @see Renderer::TextureManager::UnregisterLiveTexture()
     */
    auto UnregisterLiveTexture(const std::string& name) -> bool;

    /**
     * @brief Sets a per-frame variable's starting value for every preset, every frame.
     *
     * Applied after the preset's own starting values are loaded and before its per-frame code
     * runs, from the next frame on and across preset switches, until cleared. Per-frame code that
     * reads the variable sees the host's value; code that assigns it wins for that frame.
     *
     * @param name q1..q32 or a writable per-frame variable (zoom, rot, decay, wave_r, ...), any
     *             case. Read-only inputs (time, bass, fps, pm_*, ...) are refused.
     * @param value The value; NaN and infinities are refused.
     * @return true if the override is set.
     */
    auto SetHostVariable(const std::string& name, double value) -> bool;

    /**
     * @brief Removes a SetHostVariable() override, or all of them for an empty name.
     * @return true if an override was removed.
     */
    auto ClearHostVariable(const std::string& name) -> bool;

    void RenderFrame(uint32_t targetFramebufferObject = 0);

    /**
     * @brief Sets a user-specified time for rendering the next frame
     * Negative values will make projectM use the system clock instead.
     * @param secondsSinceStart Fractional seconds since rendering the first frame.
     */
    void SetFrameTime(double secondsSinceStart);

    /**
     * @brief Adds one frame's stereo audio and renders it at @a frameTime, shaders compiled synchronously.
     * @return false, changing nothing, if @a frameTime is not finite, is below the previous
     *         offline frame's, or @a samples is null with a non-zero @a sampleCount.
     */
    auto RenderOfflineFrame(const float* samples, unsigned int sampleCount, double frameTime, uint32_t targetFramebufferObject) -> bool;

    /**
     * @brief This engine's context: its random streams and perf timer state.
     */
    auto GetEngineContext() -> EngineContext&
    {
        return *m_engineContext;
    }

    /**
     * @brief Gives this engine its own deterministic seed, or with nullopt makes it follow the
     *        process default (RandomSeed::SetDeterministicSeed()) again.
     *
     * Covers every random draw the engine makes: noise textures, preset state, transitions,
     * shader rand_preset/rand_frame values and random texture picks.
     */
    void SetSeed(std::optional<uint32_t> seed);

    /**
     * @brief The seed set with SetSeed(), if any.
     */
    auto Seed() const -> std::optional<uint32_t>;

    /**
     * @brief Gets the time of the last frame rendered.
     * @note This will not return the value set with SetFrameTime, but the actual time used to render the last frame.
     *       If a user-specified frame time was set, this value is returned. Otherwise, the frame time measured via the
     *       system clock will be returned.
     * @return Seconds elapsed rendering the last frame since starting projectM.
     */
    auto GetFrameTime() -> double;

    void SetBeatSensitivity(float sensitivity);

    auto GetBeatSensitivity() const -> float;

    auto SoftCutDuration() const -> double;

    void SetSoftCutDuration(double seconds);

    auto HardCutDuration() const -> double;

    void SetHardCutDuration(double seconds);

    auto HardCutEnabled() const -> bool;

    void SetHardCutEnabled(bool enabled);

    auto HardCutSensitivity() const -> float;

    void SetHardCutSensitivity(float sensitivity);

    /**
     * @brief Returns the currently set preset duration in seconds.
     * @return The currently set preset duration in seconds.
     */
    auto PresetDuration() const -> double;

    void SetPresetDuration(double seconds);

    /**
     * @brief Musical-time values (tempo, beat/bar phase, sections) of the last rendered frame.
     */
    auto RhythmInfo() const -> const Audio::RhythmInfo&;

    /**
     * @brief Bass/mid/treb loudness of the last rendered frame, as presets read them.
     */
    struct BandLoudness {
        float bass{0.0f};
        float bassAtt{0.0f};
        float mid{0.0f};
        float midAtt{0.0f};
        float treb{0.0f};
        float trebAtt{0.0f};
    };

    /**
     * @brief The bass/mid/treb loudness of the last rendered frame. All zero before the first frame.
     */
    auto FrameBandLoudness() const -> const BandLoudness&;

    /**
     * @brief Overrides tempo estimation with a known tempo, 0 to clear. See projectm_set_rhythm_hint().
     */
    void SetRhythmHint(float bpm);

    auto RhythmHint() const -> float;

    /**
     * @brief Frame readback ring (projectM-4/frame_readback.h). The ring is created on first use.
     */
    auto SetReadbackDepth(uint32_t depth) -> bool;
    auto ReadbackDepth() -> uint32_t;
    auto SubmitReadback(uint32_t framebuffer, uint32_t width, uint32_t height, uint64_t tag) -> bool;
    auto PendingReadbacks() -> uint32_t;
    auto NextReadbackBytes() -> size_t;
    auto AcquireReadback(void* destination, size_t bytes, bool topRowFirst, bool wait,
                         Renderer::FrameReadbackInfo& info) -> bool;

    /**
     * @brief Locks the beat clock to a host transport. See projectm_set_rhythm_transport().
     */
    void SetRhythmTransport(const Audio::RhythmAnalyzer::Transport& transport);

    /**
     * @brief Goes back to the audio-locked beat clock. See projectm_set_rhythm_transport().
     */
    void ClearRhythmTransport();

    auto HasRhythmTransport() const -> bool;

    /**
     * @brief Sets when a preset switch is requested. See projectm_set_preset_switch_policy().
     * @param policy When to switch.
     * @param bars Preset length (Bars) or shortest preset (Section) in bars; 0 means 16.
     */
    void SetPresetSwitchPolicy(PresetSwitchPolicy policy, uint32_t bars);

    auto GetPresetSwitchPolicy() const -> PresetSwitchPolicy;

    auto PresetSwitchBars() const -> uint32_t;

    /**
     * @brief Sets the soft cut duration in beats, 0 to use seconds. See projectm_set_soft_cut_duration_beats().
     */
    void SetSoftCutDurationBeats(double beats);

    auto SoftCutDurationBeats() const -> double;

    /**
     * @brief Makes beat-detection hard cuts wait for the next beat. See projectm_set_hard_cut_on_beat().
     */
    void SetHardCutOnBeat(bool enabled);

    auto HardCutOnBeat() const -> bool;

    /**
     * @brief Delays the reported beat clock by the host's output latency. See projectm_set_rhythm_latency().
     */
    void SetRhythmLatency(double seconds);

    auto RhythmLatency() const -> double;

    /**
     * @brief Quantises musical switches to phrases of @p bars bars. See projectm_set_preset_switch_phrase().
     */
    void SetPresetSwitchPhrase(uint32_t bars);

    auto PresetSwitchPhrase() const -> uint32_t;

    /**
     * @brief Hard cut on the first downbeat after a section change. See projectm_set_section_hard_cut().
     */
    void SetSectionHardCut(bool enabled);

    auto SectionHardCut() const -> bool;

    /**
     * @brief True while a loaded preset is ready but held for the next downbeat.
     */
    auto PresetHeldForDownbeat() const -> bool;

    /**
     * @brief Returns the current frames per second value.
     * @return The current frames per second value.
     */
    auto TargetFramesPerSecond() const -> int32_t;

    /**
     * @brief Sets a new current frames per second value.
     * @param fps The new frames per second value.
     */
    void SetTargetFramesPerSecond(int32_t fps);

    auto AspectCorrection() const -> bool;

    void SetAspectCorrection(bool enabled);

    auto EasterEgg() const -> float;

    void SetEasterEgg(float value);

    void MeshSize(uint32_t& meshResolutionX, uint32_t& meshResolutionY) const;

    void SetMeshSize(uint32_t meshResolutionX, uint32_t meshResolutionY);

    /**
     * @brief Returns the current governor blur-level cap.
     * @return -1 if uncapped, otherwise the maximum BlurTexture::BlurLevel value
     *         (0 = None, 1 = Blur1, 2 = Blur2, 3 = Blur3) presets may use this frame.
     */
    auto MaxBlurLevel() const -> int32_t;

    /**
     * @brief Caps the blur level presets are allowed to render this frame.
     *
     * Used by the WASM adaptive quality governor (v2) to cut blur pass count under
     * sustained frame-budget pressure. -1 (default) leaves presets uncapped.
     * @param maxLevel -1 for uncapped, else 0-3 (see MaxBlurLevel()).
     */
    void SetMaxBlurLevel(int32_t maxLevel);

    /**
     * @brief Returns the current governor blur-texture resolution scale.
     * @return (0, 1.0]. 1.0 = no extra downscale (default).
     */
    auto BlurResolutionScale() const -> float;

    /**
     * @brief Scales the resolution blur textures are allocated at, independent of any
     * other render-resolution setting.
     *
     * Used by the WASM adaptive quality governor (v2) to shrink the blur chain more
     * aggressively than the rest of the scene under sustained frame-budget pressure -
     * blur is a low-frequency effect and tolerates it without a visible quality loss.
     * @param scale (0, 1.0]. Out-of-range values reset to 1.0 (no extra downscale).
     */
    void SetBlurResolutionScale(float scale);

    /**
     * @brief Sets the precision of the presets' feedback loop.
     *
     * Presets take it when they are loaded: the running one keeps what it has. On a device that
     * cannot render to 16-bit float it stays 8.
     * @param bits 8 or 16 bits per channel, or 0 for this build's default (ENABLE_HDR_RENDERING).
     * @return false, and nothing changed, for any other value.
     */
    auto SetFeedbackPrecision(int32_t bits) -> bool;

    /**
     * @brief Returns the value last set with SetFeedbackPrecision().
     */
    auto FeedbackPrecision() const -> int32_t;

    /**
     * @brief Sets how waves, shape outlines, motion vectors and dots are drawn, from the next frame on.
     */
    void SetLineMode(Renderer::LineMode mode);

    auto LineMode() const -> Renderer::LineMode;

    /**
     * @brief Widens or thins every line and dot (Renderer::LineRenderer::Scale()), from the next frame on.
     * @param scale The factor, limited to 0.25..8. Ignored if it is not a finite number.
     */
    void SetLineScale(float scale);

    auto LineScale() const -> float;

    /**
     * @brief Whether the render device can draw into the 16-bit float format. Needs its context current.
     */
    auto FloatFeedbackSupported() -> bool;

    /**
     * @brief The active preset's feedback precision, and what the feedback images of all loaded presets take.
     */
    auto FeedbackStats() const -> PresetFeedbackStats;

    /**
     * @brief Returns the governor's cap on feedback buffers (SetMaxFeedbackBuffers()).
     */
    auto MaxFeedbackBuffers() const -> int32_t;

    /**
     * @brief Caps the feedback buffers of presets with [pm_ext] feedback_count, Milkdrop's own included.
     *
     * Buffers above the cap are freed; their samplers read black until the cap is lifted.
     * @param count 1 (only Milkdrop's own) to 4 (default, whatever the preset asks for); clamped.
     */
    void SetMaxFeedbackBuffers(int32_t count);

    /**
     * @brief Returns the size of the raymarch pass relative to the window (SetRaymarchResolutionScale()).
     */
    auto RaymarchResolutionScale() const -> float;

    /**
     * @brief Sets the resolution presets' [pm_ext] raymarch passes render at, before the bilinear upscale.
     * @param scale 0.25 to 1 (default, the window's size); clamped.
     */
    void SetRaymarchResolutionScale(float scale);

    /**
     * @brief What the [pm_ext] blocks of the active preset, and during a transition of the next one, use.
     */
    auto ExtensionStats() const -> PresetExtensionStats;

    void TexelOffsets(float& texelOffsetX, float& texelOffsetY) const;

    void SetTexelOffsets(float texelOffsetX, float texelOffsetY);

    void Touch(float touchX, float touchY, int pressure, int touchType);

    void TouchDrag(float touchX, float touchY, int pressure);

    void TouchDestroy(float touchX, float touchY);

    void TouchDestroyAll();

    /// Turn on or off a lock that prevents projectM from switching to another preset
    void SetPresetLocked(bool locked);

    /// Returns true if the active preset is locked
    auto PresetLocked() const -> bool;

    /**
     * @brief Sets whether newly loaded presets should start with a clean (black) canvas.
     * @param enabled True to start with a clean canvas, false to copy the previous frame.
     */
    void SetPresetStartClean(bool enabled);

    /**
     * @brief Returns whether newly loaded presets start with a clean canvas.
     * @return True if presets start with a clean canvas.
     */
    auto PresetStartClean() const -> bool;

    /**
    * @brief Enables or disables transparency mode for the final framebuffer output.
    *
    * When enabled, near-black pixels in the final copy and transition shaders are
    * written as (0, 0, 0, 0) and every other pixel with alpha = 1 (valid premultiplied
    * output) so hosts can composite over video or page content.
    */
    void SetTransparencyMode(bool enabled);

    /**
     * @brief Returns whether transparency mode is enabled.
     */
    auto TransparencyMode() const -> bool;

    /**
     * @brief Sets the RGB threshold below which pixels become transparent.
     *
     * Only used when transparency mode is enabled. Default is 0.01.
     */
    void SetTransparencyThreshold(float threshold);

    /**
     * @brief Returns the current transparency threshold.
     */
    auto TransparencyThreshold() const -> float;

    /**
     * @brief Turns the temporal flash limiter on or off (default off).
     *
     * See Renderer::FlashLimiter. Off, the frame is presented exactly as without it.
     */
    void SetFlashLimitEnabled(bool enabled);

    /**
     * @brief Returns whether the flash limiter is enabled.
     */
    auto FlashLimitEnabled() const -> bool;

    /**
     * @brief Sets the flash limiter's maximum per-frame step of mean relative luminance.
     */
    void SetFlashLimitThreshold(float threshold);

    /**
     * @brief Returns the flash limiter's threshold.
     */
    auto FlashLimitThreshold() const -> float;

    /**
     * @brief Frames the flash limiter blended toward the previous frame since it was enabled.
     *
     * Reads one texel back from the GPU; poll it at most a few times a second.
     */
    auto FlashLimitClampedFrames() -> uint32_t;

    auto PCM() -> Audio::PCM&;

    auto WindowWidth() -> int;

    auto WindowHeight() -> int;

    /**
     * @brief Creates a new user sprite.
     * @param type The type of the sprite to create.
     * @param spriteData The type-dependent sprite data.
     * @return A unique, non-zero sprite identifier if the sprite was created successfully,
     *         or zero if any error occurred or the sprite limit was reached.
     */
    auto AddUserSprite(const std::string& type, const std::string& spriteData) -> uint32_t;

    /**
     * @brief Destroys a single sprite using its identifier.
     * @param spriteIdentifier The identifier of the sprite to destroy.
     */
    void DestroyUserSprite(uint32_t spriteIdentifier);

    /**
     * @brief Destroys all active user sprites.
     */
    void DestroyAllUserSprites();

    /**
     * @brief Returns the current user sprite count.
     * @return The number of currently active user sprites.
     */
    auto UserSpriteCount() const -> uint32_t;

    /**
     * @brief Sets a new limit for user sprites.
     * Any sprites above the new limit will be removed in order, oldest first.
     * @param maxSprites The new sprite limit. 0 disables sprites, 16 is the default.
     */
    void SetUserSpriteLimit(uint32_t maxSprites);

    /**
     * @brief Returns the current user sprite display limit.
     * @return The current user sprite limit.
     */
    auto UserSpriteLimit() const -> uint32_t;

    /**
     * @brief Returns a list of identifiers for all active user sprites.
     * @return A list of all active user sprite identifiers, ordered by age (oldest first).
     */
    auto UserSpriteIdentifiers() const -> std::vector<uint32_t>;

    /**
     * @brief Returns the current value of a variable in a user sprite's expression code.
     * @param spriteId The sprite ID to retrieve the value for.
     * @param variableName The variable to retrieve the value for.
     * @return The value of the requested variable and sprite.
     */
    auto UserSpriteGetVariableValue(uint32_t spriteId, const std::string& variableName) const -> double;

    /**
     * @brief Set the value of a variable in a user sprite's expression code.
     * @param spriteId The sprite ID to set the value for.
     * @param variableName The variable to set the value for.
     * @param value The new value.
     */
    void UserSpriteSetVariableValue(uint32_t spriteId, const std::string& variableName, double value);

    /**
     * @brief Draws the given texture on the active preset's main texture to get a "burn-in" effect.
     * @param openGlTextureId The OpenGL texture to draw onto the active preset(s).
     * @param left Left coordinate in pixels on the destination texture.
     * @param top Top coordinate in pixels on the destination texture.
     * @param width Width of the final image on the destination texture in pixels, can be negative to flip it horizontally.
     * @param height Height of the final image on the destination texture in pixels, can be negative to flip it vertically.
     */
    void BurnInTexture(uint32_t openGlTextureId, int left, int top, int width, int height);

private:
    void Initialize();

    /**
     * @brief Builds a texture manager for the current search paths, keeping the live textures.
     */
    void ReplaceTextureManager();

    void CheckGLSLVersion();

    auto FrameReadbackRing() -> Renderer::FrameReadback&;

    void StartPresetTransition(std::unique_ptr<Preset>&& preset, bool hardCut,
                               bool deferShaderLink = false, const std::string& filename = {});

    /**
     * @brief Makes an initialized preset the active one, directly or with a transition.
     */
    void SwitchToPreset(std::unique_ptr<Preset>&& preset, bool hardCut);

    /**
     * @brief Captures the render-thread state a background preparation needs.
     */
    auto CapturePresetPrepareContext() -> PresetPrepareContext;

    /**
     * @brief Runs @a job if needed and switches to its preset, or reports its failure.
     */
    void FinishPresetLoad(PresetPrepareJob& job, bool smoothTransition, bool deferShaderLink);

    /**
     * @brief A preset waiting for its shader programs to link before it is switched to.
     */
    struct PendingPreset {
        std::unique_ptr<Preset> preset; //!< The initialized preset.
        bool hardCut{false};            //!< Switch with a hard cut.
        std::string filename;           //!< For the preset switch failed event.
        bool holdForDownbeat{false};    //!< Requested ahead of a musical switch: switch on the next downbeat.
    };

    /**
     * @brief Requests the next preset now if a musical switch is due on the coming downbeat,
     *        or a drop cut on a section change, and arms the downbeat hold for the load.
     * @return True if a switch was requested.
     */
    auto RequestSwitchAhead(double presetSeconds) -> bool;

    /**
     * @brief Switches to a preset held for the downbeat, if this frame is one and it is ready.
     */
    void ReleaseHeldPreset();

    void LoadIdlePreset();

    auto GetRenderContext() -> Renderer::RenderContext;

    // Default mesh resolution. 80x60 improves warp/zoom/rotation fidelity vs
    // the previous 48x36 tier. The per-vertex evaluation loop
    // (PerPixelMesh::CalculateMesh()) is parallelized via OpenMP when
    // PRJM_ENABLE_OPENMP is defined. Call SetMeshSize() to use a lower
    // resolution (e.g. 64x48) on lower-end devices.
    uint32_t m_meshX{80}; //!< Per-point mesh horizontal resolution.
    uint32_t m_meshY{60}; //!< Per-point mesh vertical resolution.

    // Governor blur-level cap (see SetMaxBlurLevel()). -1 = uncapped.
    int32_t m_maxBlurLevel{-1};

    int32_t m_feedbackPrecision{0};        //!< See SetFeedbackPrecision().
    int32_t m_maxFeedbackBuffers{4};       //!< See SetMaxFeedbackBuffers().
    Renderer::LineMode m_lineMode{};       //!< See SetLineMode().
    float m_lineScale{1.0f};               //!< See SetLineScale().
    float m_raymarchResolutionScale{1.0f}; //!< See SetRaymarchResolutionScale().

    // Governor blur-texture resolution scale (see SetBlurResolutionScale()). 1.0 = uncapped.
    float m_blurResolutionScale{1.0f};

    // Default target FPS. Winamp Milkdrop defaults to 60; this value is also
    // used as the adaptive quality governor's frame budget reference on the
    // WASM build (see html/projectm-fps-governor.js). It is purely
    // informational for the renderer itself - ctx.fps (passed to presets as
    // the "fps" variable) reflects the actually measured frame rate
    // (m_measuredFps), not this target.
    uint32_t m_targetFps{60};        //!< Target frames per second.
    double m_measuredFps{60.0};      //!< Smoothed, measured frames per second (exposed to presets as "fps").
    uint32_t m_windowWidth{0};       //!< EvaluateFrameData window width. If 0, nothing is rendered.
    uint32_t m_windowHeight{0};      //!< EvaluateFrameData window height. If 0, nothing is rendered.
    double m_presetDuration{30.0};   //!< Preset duration in seconds.
    double m_softCutDuration{3.0};   //!< Soft cut transition time.
    double m_hardCutDuration{20.0};  //!< Time after which a hard cut can happen at the earliest.
    bool m_hardCutEnabled{false};    //!< If true, hard cuts based on beat detection are enabled.
    float m_hardCutSensitivity{2.0}; //!< Loudness sensitivity value for hard cuts.
    float m_beatSensitivity{1.0};    //!< General beat sensitivity modifier for presets.
    bool m_aspectCorrection{true};   //!< If true, corrects aspect ratio for non-rectangular windows.
    float m_easterEgg{1.0};          //!< Random preset duration modifier. See TimeKeeper class.
    float m_previousFrameVolume{};   //!< Volume in previous frame, used for hard cuts.

    Audio::RhythmInfo m_rhythmInfo;                           //!< Musical-time values of the last rendered frame.
    BandLoudness m_bandLoudness;                              //!< Bass/mid/treb loudness of the last rendered frame.
    std::unique_ptr<PresetSwitchScheduler> m_switchScheduler; //!< Timer or musical preset switching, beat-aligned hard cuts.
    double m_softCutDurationBeats{0.0};                       //!< Soft cut length in beats, 0 = use m_softCutDuration.
    float m_texelOffsetX{0.0};       //!< Horizontal warp shader texel offset
    float m_texelOffsetY{0.0};       //!< Vertical warp shader texel offset

    std::vector<std::string> m_textureSearchPaths;       ///!< List of paths to search for texture files
    Renderer::TextureLoadCallback m_textureLoadCallback; //!< Optional callback for loading textures from non-filesystem sources.

    /** Timing information */
    int m_frameCount{0}; //!< Rendered frame count since start

    bool m_presetLocked{false};           //!< If true, the preset change event will not be sent.
    bool m_presetChangeNotified{false};   //!< Stores whether the user has been notified that projectM wants to switch the preset.
    bool m_presetStartClean{false};       //!< If true, new presets start with a black canvas instead of the previous frame.
    bool m_transparencyMode{false};       //!< If true, near-black final-output pixels are written as (0, 0, 0, 0), the rest opaque.
    float m_transparencyThreshold{0.01f}; //!< RGB max-component threshold for transparency mode.

    /**
     * This engine's EngineContext: its random numbers. Installed as EngineContext::Current() on
     * every entry point that can draw, and shared with in-flight PresetPrepareJobs.
     */
    std::shared_ptr<EngineContext> m_engineContext;

    std::shared_ptr<PresetFactoryManager> m_presetFactoryManager; //!< Provides access to all available preset factories. Shared with in-flight PresetPrepareJobs.

    Audio::PCM m_audioStorage;                                                    //!< Audio data buffer and analyzer instance.
    std::unique_ptr<Renderer::TextureManager> m_textureManager;                   //!< The texture manager.
    std::unique_ptr<MilkdropPreset::AudioTextures> m_audioTextures;               //!< sampler_pm_fft & co. for [pm_ext] audio_tex=1 presets.
    std::map<std::string, double> m_hostVariables;                                //!< SetHostVariable() overrides by lower-case name.
    std::unique_ptr<Renderer::ShaderCache> m_shaderCache;                         //!< The global shader cache.
    std::unique_ptr<Renderer::UniformRingBuffer> m_uniformRing;                   //!< Per-draw uniform blocks (EngineContext::UniformRing()).
    std::unique_ptr<Renderer::RenderGraph> m_frameGraph;                          //!< The frame's top-level passes, declared each frame.
    std::unique_ptr<Renderer::TransitionShaderManager> m_transitionShaderManager; //!< The transition shader manager.
    std::unique_ptr<Renderer::CopyTexture> m_textureCopier;                       //!< Class that copies textures 1:1 to another texture or framebuffer.
    std::unique_ptr<Renderer::FrameReadback> m_frameReadback;                     //!< Async readback ring (frame_readback.h), created on first use.
    std::unique_ptr<Renderer::FlashLimiter> m_flashLimiter;                       //!< Opt-in temporal flash limiter applied before present.
    std::unique_ptr<Preset> m_activePreset;                                       //!< Currently loaded preset.
    std::unique_ptr<Preset> m_transitioningPreset;                                //!< Destination preset when smooth preset switching.
    bool m_switchHoldArmed{false};       //!< The next load was requested ahead of a downbeat.
    std::uint64_t m_switchHoldBeat{0};   //!< Beat index when the hold was armed.
    std::unique_ptr<PendingPreset> m_pendingPreset;                               //!< Next preset, while its shader programs link.
    bool m_parallelShaderCompileSupported{false};                                 //!< The GL context supports KHR_parallel_shader_compile.
    double m_lastOfflineFrameTime{0.0};                                           //!< RenderOfflineFrame() refuses earlier times.
    bool m_parallelShaderCompileEnabled{true};                                    //!< SetParallelShaderCompile().
    std::unique_ptr<Renderer::PresetTransition> m_transition;                     //!< Transition effect used for blending.
    std::unique_ptr<TimeKeeper> m_timeKeeper;                                     //!< Keeps the different timers used to render and switch presets.
    std::unique_ptr<UserSprites::SpriteManager> m_spriteManager;                  //!< Manages all types of user sprites.
};

} // namespace libprojectM
