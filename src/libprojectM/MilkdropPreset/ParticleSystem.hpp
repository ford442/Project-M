/**
 * @file ParticleSystem.hpp
 * @brief One [pm_ext] particles_N_ block: sprites whose equations run on the GPU, or few on the CPU.
 */
#pragma once

#include "PerPixelGlslLowering.hpp"
#include "PresetExtensions.hpp"

#include <Renderer/Device/RenderDevice.hpp>
#include <Renderer/Sampler.hpp>
#include <Renderer/Shader.hpp>
#include <Renderer/UniformBlocks.hpp>
#include <Renderer/VertexInput.hpp>

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace libprojectM {
namespace MilkdropPreset {

class ParticleProgram;
class PerFrameContext;
class PresetState;

/**
 * @brief Simulates and draws one particle system (docs/MILK_PRESET_GUIDE.md "Particles").
 *
 * A particle's state is one texel in each of three float textures (position and velocity, colour,
 * size), read from one set and written to the other by a full-screen pass every frame. The pass runs
 * the block's equations, compiled to GLSL by PerPixelGlslLowering::LowerParticles(). The draw is one
 * instanced quad whose vertex shader fetches the texel.
 *
 * Without float render targets, the evaluator's expression tree or a GLSL device, the evaluator runs
 * the same equations on the CPU for at most MaxCpuCount particles, whose state is a vertex buffer.
 * Both paths give the same picture: births, start values and rand() are functions of the particle,
 * its birth and the engine's seed, not of an order of evaluation.
 *
 * Births need no state. The particles' lives start 1/count of a life apart, the last particle's first,
 * so the system fills up over the first life and then emits evenly. Generation, age and "born this frame" follow
 * from the clock alone.
 */
class ParticleSystem
{
public:
    /** @brief The most particles the CPU path simulates. */
    static constexpr int MaxCpuCount = 4096;

    /** @brief The most rand() calls one program (init_ or per_particle_) may contain. */
    static constexpr int MaxRandCalls = 32;

    /**
     * @param presetState The preset's state, whose gmegabuf and registers the CPU path shares.
     * @param desc The block. Its counts and times are clamped already (PresetExtensions).
     */
    ParticleSystem(PresetState& presetState, ParticleSystemDesc desc);
    ~ParticleSystem();

    ParticleSystem(const ParticleSystem&) = delete;
    auto operator=(const ParticleSystem&) -> ParticleSystem& = delete;

    /**
     * @brief Compiles the equations and shaders and picks the path. Never throws for bad preset
     *        code: that is a warning, and the preset renders without the block.
     */
    void Compile(const PresetState& presetState);

    /** @brief See MilkdropPreset::ShaderCompilePending(). */
    [[nodiscard]] auto IsCompilePending() const -> bool;
    /** @brief See MilkdropPreset::ShaderCompileComplete(). */
    [[nodiscard]] auto IsCompileComplete() const -> bool;
    /** @brief Finishes a deferred compile. */
    void FinishCompile();

    /**
     * @brief Advances the system by one frame. Outside render passes.
     */
    void Update(const PresetState& presetState, const PerFrameContext& perFrameContext);

    /**
     * @brief Draws the particles into the open render pass.
     */
    void Draw(const PresetState& presetState);

    /** @brief False once the block was refused: Update() and Draw() then do nothing. */
    [[nodiscard]] auto Enabled() const -> bool;
    /** @brief The number of particles simulated, 0 when not Enabled(). */
    [[nodiscard]] auto Count() const -> int;
    /** @brief Whether the equations run on the GPU. */
    [[nodiscard]] auto OnGpu() const -> bool;
    [[nodiscard]] auto Layer() const -> ParticleSystemDesc::Layer;

    /**
     * @brief Replaces every rand(n) in equation code by (pmrandN*max(1,floor(n))), one variable per call.
     *
     * The evaluator's rand(n) is a number from 0 to floor(n), at least 1; pmrandN is that number for a
     * range of 1, loaded before the code runs (RandomNumber()).
     * @param code Equation code. Comments become blanks.
     * @param[out] calls The number of calls replaced.
     */
    static auto ReplaceRandCalls(const std::string& code, int& calls) -> std::string;

    /**
     * @brief The stateless random numbers of a particle, 0..1: the same function in GLSL and here.
     * @param seed The system's seed.
     * @param particle The particle's index.
     * @param generation Which of its lives, from 1.
     * @param number Which number: a rand() call or a start value.
     */
    static auto RandomNumber(uint32_t seed, uint32_t particle, uint32_t generation, uint32_t number) -> float;

private:
    /** @brief What a particle keeps from frame to frame, laid out as the instance buffer. */
    struct Particle {
        std::array<float, 4> motion{}; //!< x, y, vx, vy
        std::array<float, 4> color{};  //!< r, g, b, a
        float size{};
    };

    /** @brief One set of state textures and the render target that writes it. */
    struct StateImage {
        std::array<Renderer::Device::TextureHandle, 3> textures{}; //!< motion, color, size
        Renderer::Device::RenderTargetHandle target;
    };

    void Refuse(const std::string& reason);
    auto StartGpu(const std::string& equations, bool defer) -> bool;
    void StartCpu(const std::string& reason);
    auto CreateState(Renderer::Device::TextureFormat motionFormat) -> bool;
    void DestroyState();
    void AdvanceClock(float time);
    void UpdateOnGpu(const PerPixelUniforms& frame, float aspectX, float aspectY);
    void UpdateOnCpu(const PerPixelUniforms& frame, float aspectX, float aspectY);
    auto DrawShader(const PresetState& presetState, bool sprite) -> std::shared_ptr<Renderer::Shader>;

    Renderer::Device::IRenderDevice* m_device{&Renderer::Device::Current()}; //!< Owns the state and buffers.

    ParticleSystemDesc m_desc;
    uint32_t m_seed{};
    int m_count{};
    bool m_enabled{false};
    bool m_onGpu{false};
    bool m_hasSprite{false};

    std::unique_ptr<ParticleProgram> m_init;
    std::unique_ptr<ParticleProgram> m_perParticle;

    std::optional<float> m_lastTime;
    float m_deltaTime{};      //!< Seconds this frame advances by, 0..0.1.
    uint32_t m_clock{};       //!< Whole lives since the start.
    double m_clockFraction{}; //!< The rest, 0..1.
    uint32_t m_clockBefore{}; //!< The clock of the frame before.
    float m_clockFractionBefore{};

    // GPU path.
    std::unique_ptr<Renderer::Shader> m_updateShader;
    std::array<StateImage, 2> m_state{};
    int m_current{}; //!< The state image the last update wrote.
    int m_stateWidth{};
    int m_stateHeight{};

    // CPU path.
    std::vector<Particle> m_particles;
    Renderer::Device::BufferHandle m_instances;

    std::shared_ptr<Renderer::Shader> m_drawShader;
    Renderer::Sampler m_spriteSampler{Renderer::Device::WrapMode::ClampToEdge, Renderer::Device::FilterMode::Linear};
    Renderer::VertexInput m_vertexInput;
    Renderer::UniformBlockWriter m_uniforms;
};

} // namespace MilkdropPreset
} // namespace libprojectM
