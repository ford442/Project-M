/**
 * @file RaymarchPass.hpp
 * @brief The full-screen raymarch pass of a <tt>[pm_ext]</tt> preset (#417 phase 4).
 *
 * <tt>raymarch_shader_1..</tt> is an HLSL pixel shader like the composite shader, compiled with
 * RAYMARCH_STEPS as a constant. It draws into a target of its own, at the resolution the quality
 * governor allows, and the result is blended bilinearly into the image before the warp
 * (<tt>raymarch_layer=warp</tt>) or into the one the composite reads. See
 * docs/MILK_PRESET_GUIDE.md "Raymarch pass".
 */
#pragma once

#include "MilkdropShader.hpp"
#include "PresetExtensions.hpp"

#include <Renderer/CopyTexture.hpp>
#include <Renderer/FeedbackFormat.hpp>
#include <Renderer/Framebuffer.hpp>
#include <Renderer/Mesh.hpp>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>

namespace libprojectM {
namespace MilkdropPreset {

class PerFrameContext;
class PresetState;

class RaymarchPass
{
public:
    static constexpr float MinResolutionScale{0.25f}; //!< The least RenderContext::raymarchResolutionScale renders at.

    RaymarchPass();

    /**
     * @brief Analyses the pass's shader. One that is not valid is logged and leaves the pass off.
     * @param desc The preset's raymarch_ block.
     * @param options What the preset's extensions add to its shaders.
     */
    void Load(const RaymarchPassDesc& desc, const ShaderTranspiler::ShaderOptions& options);

    /**
     * @brief Whether there is a pass to draw: a preset with a raymarch block whose shader compiled.
     */
    [[nodiscard]] auto Enabled() const -> bool;

    /**
     * @brief Where the pass is blended in.
     */
    [[nodiscard]] auto Layer() const -> RaymarchPassDesc::Layer;

    /**
     * @brief Whether the shader reads the picture (sampler_main or a macro for it), so the caller has
     *        to provide it in Milkdrop's orientation (PresetState::mainTexture).
     */
    [[nodiscard]] auto ReadsMainTexture() const -> bool;

    /**
     * @brief Loads textures and compiles the shader. An error is logged and turns the pass off.
     */
    void Compile(PresetState& presetState);

    /**
     * @brief Whether the shader is still linking in the background.
     */
    [[nodiscard]] auto IsCompilePending() const -> bool;

    /**
     * @brief Whether a background link has finished. Does not block.
     */
    [[nodiscard]] auto IsCompileComplete() const -> bool;

    /**
     * @brief Finishes a background link. An error is logged and turns the pass off.
     */
    void FinishCompile(PresetState& presetState);

    /**
     * @brief Renders the shader into the pass's target. Opens a render pass of its own.
     *
     * The target is RenderContext::raymarchResolutionScale of the viewport's size, top row first
     * like the preset's framebuffers.
     */
    void Render(const PresetState& presetState, const PerFrameContext& perFrameContext);

    /**
     * @brief Blends the rendered image over the open render pass's target.
     * @param flipVertical True for a target in the orientation the preset's shaders read.
     */
    void Blend(Renderer::ShaderCache& shaderCache, bool flipVertical);

    /**
     * @brief The size it last rendered at, 0 without a pass.
     */
    [[nodiscard]] auto Width() const -> int;
    [[nodiscard]] auto Height() const -> int;

    /**
     * @brief The memory of the image the pass renders into.
     */
    [[nodiscard]] auto MemoryBytes() const -> uint64_t;

    /**
     * @brief The step count the shader is compiled with.
     */
    [[nodiscard]] auto Steps() const -> int;

private:
    /**
     * @brief Turns the pass off after an error, and says why.
     */
    void Disable(const std::string& reason);

    RaymarchPassDesc m_desc;                                            //!< The preset's block.
    std::unique_ptr<MilkdropShader> m_shader;                           //!< Null: no pass.
    bool m_readsMain{false};                                            //!< See ReadsMainTexture().
    Renderer::Mesh m_quad;                                              //!< The whole screen, uv 0,0 at the top left.
    std::unique_ptr<Renderer::Framebuffer> m_target;                    //!< What the shader draws into, created on first use.
    Renderer::FeedbackFormat m_format{Renderer::FeedbackFormat::RGBA8}; //!< Its format.
    std::unique_ptr<Renderer::CopyTexture> m_blend;                     //!< Draws the target over the picture, created on first use.
};

} // namespace MilkdropPreset
} // namespace libprojectM
