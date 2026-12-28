#pragma once

#include "Filters.hpp"
#include "MilkdropShader.hpp"
#include "SaturateImage.hpp"
#include "ShaderPassChain.hpp"
#include "VideoEcho.hpp"

#include <Renderer/Mesh.hpp>

#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>

namespace libprojectM {
namespace MilkdropPreset {

/**
 * @brief Draws the final composite effect, either a shader or Milkdrop 1 effects.
 */
class FinalComposite
{
public:
    FinalComposite();

    /**
     * @brief Loads the composite shader, if the preset uses one.
     * @param presetState The preset state to retrieve the shader from.
     */
    void LoadCompositeShader(const PresetState& presetState);

    /**
     * @brief Loads the composite shader, using one prepared off the render thread if given.
     * @param presetState The preset state to retrieve the shader version and code from.
     * @param prepared The prepared composite shader (see MilkdropPreparedPreset). Used only if the
     *                 preset uses a composite shader; nullopt analyses presetState's code instead.
     */
    void LoadCompositeShader(const PresetState& presetState, std::optional<PreparedMilkdropShader> prepared);

    /**
     * @brief Analyses the composite shader code the way LoadCompositeShader() does, without GL. Any thread.
     *
     * Only meaningful if the preset uses a composite shader (compositeShaderVersion > 0).
     * @param compositeShader The preset's composite shader code (PresetState::compositeShader).
     * @return The analysed source: the preset's own code, or the default composite shader if it
     *         has none or its code fails to preprocess.
     */
    static auto SelectCompositeShaderSource(const std::string& compositeShader, const ShaderTranspiler::ShaderOptions& options) -> MilkdropShaderSource;

    /**
     * @brief Loads the required textures and compiles the composite shader.
     * @param presetState The preset state to retrieve the configuration values from.
     */
    void CompileCompositeShader(PresetState& presetState);

    /**
     * @brief Loads the extra composite passes (PresetState::compositePassShaders, #229). Call after LoadCompositeShader().
     *
     * Skipped without a composite shader that samples sampler_lastpass (including when the
     * default shader replaced one that failed to preprocess). A pass that fails to preprocess,
     * like one that fails to compile, puts the preset on the default composite shader.
     * @param presetState The preset state to retrieve the pass code from.
     */
    void LoadCompositePasses(const PresetState& presetState);

    /**
     * @brief Number of extra composite passes before the composite shader.
     */
    auto CompositePassCount() const -> int;

    /**
     * @brief Whether the composite shader program is still linking (RenderContext::deferShaderLink).
     */
    auto IsCompositeShaderCompilePending() const -> bool;

    /**
     * @brief Whether a deferred composite shader link has finished. Does not block.
     */
    auto IsCompositeShaderCompileComplete() const -> bool;

    /**
     * @brief Finishes a deferred composite shader link; falls back to the default composite
     *        shader if it failed, as CompileCompositeShader() does.
     * @param presetState The preset state. Its render context must not defer shader links.
     */
    void FinishCompositeShader(PresetState& presetState);

    /**
     * @brief Renders the composite quad with the appropriate effects or shaders.
     * @param presetState The preset state to retrieve the configuration values from.
     * @param presetPerFrameContext The per-frame context to retrieve the initial vars from.
     */
    void Draw(const PresetState& presetState,
              const PerFrameContext& perFrameContext);

    /**
     * @brief Returns if the final composite is using a shader or classic filters.
     * @return true if the final composite is done via a shader, false if not.
     */
    auto HasCompositeShader() const -> bool;

    /**
     * @brief How many times any FinalComposite has rebuilt and uploaded its mesh.
     *
     * The mesh only depends on the viewport size, so this should move once per resize, not
     * once per frame. Process-wide; tests read it as a delta.
     */
    static auto MeshRebuildCount() -> uint64_t;

private:
    /**
     * @brief Replaces the composite shader with the default one and compiles it.
     * @param presetState The preset state.
     */
    void FallBackToDefaultCompositeShader(PresetState& presetState, const std::string& reason);

    /**
     * Composite mesh vertex with all required attributes.
     */
    struct MeshVertex {
        float x{}; //!< Vertex X coordinate.
        float y{}; //!< Vertex Y coordinate.
        float r{}; //!< Vertex red color value.
        float g{}; //!< Vertex green color value.
        float b{}; //!< Vertex blue color value.
        float a{}; //!< Vertex alpha value.
        float u{}; //!< Texture X coordinate.
        float v{}; //!< Texture Y coordinate.
        float radius{};
        float angle{};
    };

    /**
     * @brief Initializes the vertex array and fills in static data if needed.
     *
     * The vertices will only be reinitialized if the viewport size changed.
     *
     * @param presetState The preset state to retrieve the configuration values from.
     */
    void InitializeMesh(const PresetState& presetState);

    /**
     * @brief The composite draw's pipeline: @a shader, no blending, the mesh and the radius/angle
     *        buffer at attribute location 3.
     */
    auto CompositePipeline(const Renderer::Shader& shader) const -> Renderer::Device::PipelineDesc;

    static float SquishToCenter(float x, float exponent);

    static void UvToMathSpace(float aspectX, float aspectY,
                              float u, float v, float& rad, float& ang);

    /**
     * @brief Calculates the randomized, slowly changing diffuse colors.
     * @param presetState The preset state to retrieve the configuration values from.
     */
    void ApplyHueShaderColors(const PresetState& presetState);

    static constexpr int compositeGridWidth{32};
    static constexpr int compositeGridHeight{24};
    static constexpr int vertexCount{compositeGridWidth * compositeGridHeight};
    static constexpr int indexCount{(compositeGridWidth - 2) * (compositeGridHeight - 2) * 6};

    Renderer::Mesh m_compositeMesh;                                                                 //!< The composite shader mesh.
    Renderer::VertexBuffer<Renderer::Point> m_radiusAngle{Renderer::VertexBufferUsage::StreamDraw}; //!< Additional vertex attribute array for radius and angle.

    static inline std::atomic<uint64_t> s_meshRebuildCount{0}; //!< Composite mesh rebuilds, all instances (for tests).

    int m_viewportWidth{};  //!< Last known viewport width.
    int m_viewportHeight{}; //!< Last known viewport height.

    std::unique_ptr<MilkdropShader> m_compositeShader;                              //!< The composite shader. Either preset-defined or empty.
    ShaderPassChain m_compositePasses{MilkdropShader::ShaderType::CompositeShader}; //!< Extra passes before m_compositeShader (comp_nPasses).
    std::unique_ptr<VideoEcho> m_videoEcho;                                         //!< Video echo effect. Used if no composite shader is loaded and video echo is enabled.
    SaturateImage m_saturate;                                                       //!< Limits a float target to 1 before the filters.
    std::unique_ptr<Filters> m_filters;                                             //!< Color post-processing filters. Used if no composite shader is loaded.
};

} // namespace MilkdropPreset
} // namespace libprojectM
