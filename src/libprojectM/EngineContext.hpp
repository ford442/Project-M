#pragma once

#include "Logging.hpp"
#include "PerfTimers.hpp"
#include "Renderer/Device/RenderDevice.hpp"
#include "Renderer/ShaderTranspileCache.hpp"

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <random>

namespace libprojectM {

namespace Renderer {
class UniformRingBuffer;
} // namespace Renderer

/**
 * @brief State that belongs to one engine (one ProjectM instance) rather than to the process.
 *
 * Today: random numbers. Everything an engine draws -- per-domain seeds (noise textures, preset
 * state, transitions), the stream MilkdropShader's rand_preset/rand_frame values come from,
 * random texture picks -- goes through the engine's context, so two engines in one process
 * do not disturb each other and one engine can be made deterministic on its own.
 *
 * Code deep in the renderer reaches the context through Current(): ProjectM installs its own
 * with a ScopedEngineContext on every entry point that can draw, and a PresetPrepareJob
 * installs the one it was created with while it runs. Outside any engine, Current() is a
 * process-wide default context.
 *
 * Seeding: an engine follows the process default (RandomSeed::SetDeterministicSeed(),
 * projectm_set_deterministic_seed()) until it is given a seed of its own with SetSeed().
 */
class EngineContext
{
public:
    /**
     * @brief Render-path ablation switches (bits of RenderPathFlags()), the PROJECTM_RENDER_PATH_*
     *        values of projectm_set_render_path_flags().
     */
    enum RenderPathFlag : uint32_t
    {
        BlurCopyPath = 1,     //!< Legacy render-to-scratch + texture copy blur (PROJECTM_BLUR_COPY_PATH=1).
        CopyShaderPath = 2,   //!< Fullscreen-quad texture copies instead of blits (PROJECTM_COPY_SHADER_PATH=1).
        PerPixelForceCpu = 4, //!< Per-pixel equations stay on the CPU evaluator (PROJECTM_PER_PIXEL_EVAL=cpu).
    };

    EngineContext();

#ifdef PROJECTM_WEBGPU
    /// A context whose engine renders with @a device instead of a GlDevice of its own.
    explicit EngineContext(std::unique_ptr<Renderer::Device::IRenderDevice> device);
#endif

    EngineContext(const EngineContext&) = delete;
    auto operator=(const EngineContext&) -> EngineContext& = delete;

    /**
     * @brief Gives this engine its own seed (deterministic), or nullopt to follow the process
     *        default again. Restarts the engine's random stream.
     */
    void SetSeed(std::optional<uint32_t> seed);

    /**
     * @brief The seed this engine was given with SetSeed(), if any.
     */
    auto OwnSeed() const -> std::optional<uint32_t>;

    /**
     * @brief Whether this engine currently draws deterministically (its own seed, or a
     *        deterministic process default).
     */
    auto IsDeterministic() const -> bool;

    /**
     * @brief A seed for one consumer, named by @a domain. Deterministic: a stable function of
     *        the effective seed and the domain. Otherwise: from std::random_device.
     */
    auto SeedFor(const char* domain) const -> uint32_t;

    /**
     * @brief The next value of the engine's random stream, uniform over 32 bits.
     *
     * One stream per engine, for consumers that draw a sequence (each shader its own values,
     * each random texture its own pick). Deterministic engines restart it whenever their
     * effective seed is set. Thread-safe.
     */
    auto NextRandom() -> uint32_t;

    /**
     * @brief This engine's perf timer state: frame timings, current GPU stage and its own
     * GPU stage callback. See Perf::State.
     */
    auto PerfState() -> Perf::State&
    {
        return m_perfState;
    }

    /**
     * @brief This engine's transpiled-GLSL cache hooks and key. See
     * Renderer::TranspileCacheState.
     */
    auto TranspileCache() -> Renderer::TranspileCacheState&
    {
        return m_transpileCache;
    }

    /**
     * @brief This engine's render device, made Renderer::Device::Current() by
     * ScopedEngineContext. Null for the process default context, whose code draws
     * through the process default device.
     */
    auto RenderDevice() -> Renderer::Device::IRenderDevice*
    {
        return m_device.get();
    }

    /**
     * @brief The ring this engine's per-draw uniform blocks are written to, on its device. The
     * engine (ProjectM) owns it and starts a frame on it every frame. Null for the process default
     * context: code outside any engine writes to a ring its drawing object owns
     * (Renderer::UniformBlockWriter), because the process device is not tied to one GL context.
     */
    auto UniformRing() const -> Renderer::UniformRingBuffer*
    {
        return m_uniformRing;
    }

    /// Set by the engine that owns the ring, cleared before it goes.
    void SetUniformRing(Renderer::UniformRingBuffer* ring)
    {
        m_uniformRing = ring;
    }

    /**
     * @brief Sets (or, with a null function, removes) this engine's log callback. Messages
     * logged inside the engine go to it unless the thread has its own (projectm_set_log_callback()
     * with current_thread_only); without one they go to the global callback.
     */
    void SetLogCallback(Logging::UserCallback callback);

    /// This engine's log callback; a null function if it has none.
    auto LogCallback() const -> Logging::UserCallback;

    /**
     * @brief Sets this engine's minimum log level, or with LogLevel::NotSet makes it follow
     * the global level. A thread level still takes precedence.
     */
    void SetLogLevel(Logging::LogLevel level);

    /// This engine's log level; LogLevel::NotSet if it follows the global level.
    auto LogLevel() const -> Logging::LogLevel;

    /**
     * @brief This engine's render-path switches (RenderPathFlag bits). Each path is decided
     * when the engine first needs it (a blur target, a texture copy, a preset's per-pixel
     * code), so set them before the first preset renders. A new context starts from the
     * PROJECTM_* environment variables, read when it is constructed.
     */
    auto RenderPathFlags() const -> uint32_t
    {
        return m_renderPathFlags.load(std::memory_order_relaxed);
    }

    /// Replaces this engine's render-path switches. See RenderPathFlags().
    void SetRenderPathFlags(uint32_t flags)
    {
        m_renderPathFlags.store(flags, std::memory_order_relaxed);
    }

    /// Whether @a flag is set for this engine.
    auto HasRenderPath(RenderPathFlag flag) const -> bool
    {
        return (RenderPathFlags() & flag) != 0;
    }

    /**
     * @brief The lock projectM-Eval takes around this engine's expression-evaluator memory
     *        (gmegabuf/megabuf block allocation and free), through
     *        projectm_eval_memory_host_lock_mutex() (MilkdropPreset/EvalLibMutex.cpp).
     *
     * Per engine: every buffer the evaluator is given belongs to one engine (a preset's
     * PresetState, the engine's sprites), so two engines never wait on each other.
     */
    auto EvalMemoryMutex() -> std::mutex&
    {
        return m_evalMemoryMutex;
    }

    /// The switches the PROJECTM_BLUR_COPY_PATH / PROJECTM_COPY_SHADER_PATH /
    /// PROJECTM_PER_PIXEL_EVAL environment variables ask for.
    static auto RenderPathFlagsFromEnvironment() -> uint32_t;

    /**
     * @brief The context code on this thread draws from: the innermost ScopedEngineContext's,
     *        or the process default.
     */
    static auto Current() -> EngineContext&;

    /**
     * @brief The process-wide default context, used outside any engine.
     */
    static auto ProcessDefault() -> EngineContext&;

    /**
     * @brief Sets (or with nullopt clears) the seed every engine without its own seed follows.
     */
    static void SetProcessSeed(std::optional<uint32_t> seed);

    /**
     * @brief The process-wide seed, if set.
     */
    static auto ProcessSeed() -> std::optional<uint32_t>;

private:
    struct ProcessDefaultTag {
    };
    explicit EngineContext(ProcessDefaultTag);

    /** @brief The seed in effect: OwnSeed(), else the process seed. */
    auto EffectiveSeed() const -> std::optional<uint32_t>;

    mutable std::mutex m_mutex;
    std::optional<uint32_t> m_ownSeed;
    std::mt19937 m_stream;
    uint64_t m_streamEpoch{0}; //!< The process seed epoch m_stream was last restarted for.

    Perf::State m_perfState;
    Renderer::TranspileCacheState m_transpileCache;
    std::unique_ptr<Renderer::Device::IRenderDevice> m_device;
    Renderer::UniformRingBuffer* m_uniformRing{nullptr}; //!< Owned by the engine, see UniformRing().

    mutable std::mutex m_logMutex;
    Logging::UserCallback m_logCallback;
    Logging::LogLevel m_logLevel{Logging::LogLevel::NotSet};

    std::atomic<uint32_t> m_renderPathFlags{0};

    std::mutex m_evalMemoryMutex;
};

/**
 * @brief Makes @a context EngineContext::Current() on this thread for its lifetime.
 */
class ScopedEngineContext
{
public:
    explicit ScopedEngineContext(EngineContext& context);
    ~ScopedEngineContext();

    ScopedEngineContext(const ScopedEngineContext&) = delete;
    auto operator=(const ScopedEngineContext&) -> ScopedEngineContext& = delete;

private:
    EngineContext* m_previous;
    std::optional<Renderer::Device::ScopedDevice> m_device;
};

} // namespace libprojectM
