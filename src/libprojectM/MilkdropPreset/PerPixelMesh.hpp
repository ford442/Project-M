#pragma once

#include "PerPixelGlslLowering.hpp"
#include "ShaderPassChain.hpp"

#include <Renderer/Mesh.hpp>
#include <Renderer/Shader.hpp>
#include <Renderer/UniformBlocks.hpp>

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace libprojectM {
namespace MilkdropPreset {

class PresetState;
class PerFrameContext;
class PerPixelContext;
class MilkdropShader;
struct MilkdropShaderSource;
struct PreparedMilkdropShader;

/**
 * @brief The "per-pixel" transformation mesh.
 *
 * This mesh is responsible for most of the motion types in presets. Each mesh vertex
 * is transposed (also scaled, from the center) or rotated to create a frame-by-frame motion.
 * Fragment shader interpolation is then used to create smooth transitions in the space
 * between the grid points.
 *
 * A higher resolution grid means better quality, especially for rotations, but also quickly
 * increases the CPU usage as the per-pixel expression needs to be run for every grid point.
 *
 * The mesh size can be changed between frames, the class will reallocate the buffers if needed.
 */
class PerPixelMesh
{
public:
    PerPixelMesh();

    /**
     * @brief Loads the warp shader, if the preset uses one.
     * @param presetState The preset state to retrieve the shader from.
     */
    void LoadWarpShader(const PresetState& presetState);

    /**
     * @brief Loads a warp shader prepared off the render thread (see MilkdropPreparedPreset).
     * @param prepared The prepared warp shader, or nullopt if the preset uses none.
     */
    void LoadWarpShader(std::optional<PreparedMilkdropShader> prepared);

    /**
     * @brief Analyses the warp shader code the way LoadWarpShader() does, without GL. Any thread.
     * @param warpShaderVersion The preset's warp shader version (PresetState::warpShaderVersion).
     * @param warpShader The preset's warp shader code (PresetState::warpShader).
     * @return The analysed source, or nullopt if the preset uses no warp shader or its code fails
     *         to preprocess (the preset then runs without one, as in LoadWarpShader()).
     */
    static auto SelectWarpShaderSource(int warpShaderVersion, const std::string& warpShader,
                                       const ShaderTranspiler::ShaderOptions& options) -> std::optional<MilkdropShaderSource>;

    /**
     * @brief Loads the extra warp passes (PresetState::warpPassShaders, #229). Call after LoadWarpShader().
     *
     * Without a warp shader of its own (none declared, or its code failed to preprocess) or one
     * that samples sampler_lastpass, the passes would feed nothing and are not loaded. A pass that fails to preprocess drops the
     * warp shader, as a warp shader that fails to compile does.
     * @param presetState The preset state to retrieve the pass code from.
     */
    void LoadWarpPasses(const PresetState& presetState);

    /**
     * @brief Number of extra warp passes before the warp shader.
     */
    auto WarpPassCount() const -> int;

    /**
     * @brief Loads the required textures and compiles the warp shader and its extra passes.
     *
     * If any of them fails, the preset runs on the default warp shader, without extra passes.
     * @param presetState The preset state to retrieve the configuration values from.
     */
    void CompileWarpShader(PresetState& presetState);

    /**
     * @brief Whether the warp shader program is still linking (RenderContext::deferShaderLink).
     */
    auto IsWarpShaderCompilePending() const -> bool;

    /**
     * @brief Whether a deferred warp shader link has finished. Does not block.
     */
    auto IsWarpShaderCompileComplete() const -> bool;

    /**
     * @brief Finishes a deferred warp shader link; drops the warp shader if it failed, as CompileWarpShader() does.
     * @param presetState The preset state.
     */
    void FinishWarpShader(PresetState& presetState);

    /**
     * @brief Renders the transformation mesh.
     * @param presetState The preset state to retrieve the configuration values from.
     * @param presetPerFrameContext The per-frame context to retrieve the initial vars from.
     * @param perPixelContext The per-pixel code context to use on thread 0.
     * @param perPixelContextPool Additional per-pixel code contexts, one per OpenMP worker
     *                            thread 1..N-1, used to evaluate per-vertex code in parallel.
     */
    void Draw(const PresetState& presetState,
              const PerFrameContext& perFrameContext,
              PerPixelContext& perPixelContext,
              const std::vector<std::unique_ptr<PerPixelContext>>& perPixelContextPool);

    /**
     * @brief Returns true if a custom HLSL warp shader is loaded for this preset.
     *
     * When false, the default warp shader is used and the pre-warp CopyTexture
     * flip pass can be skipped; the fragment shader handles the UV flip instead.
     */
    auto HasCustomWarpShader() const -> bool;


    /**
     * @brief The per-frame values generated per-pixel and per-particle code reads: the seeds of the
     *        ten transform channels, q1..q32 and the read-only scalars after the per-frame code.
     */
    static auto PerFrameValues(const PresetState& presetState, const PerFrameContext& perFrameContext) -> PerPixelUniforms;

private:
    Renderer::UniformBlockWriter m_uniforms; //!< Writes this object's uniform blocks (UniformBlocks.hpp).
    /**
     * Vertex attributes for radius and angle.
     */
    struct RadiusAngle {
        float radius{};
        float angle{};
    };

    /**
     * Vertex attributes for zoom, zoom exponent, rotation and warp strength.
     */
    struct ZoomRotWarp {
        float zoom{};
        float zoomExp{};
        float rot{};
        float warp{};
    };

    /**
     * @brief The warp draw's pipeline: @a shader, no blending, the mesh and per-vertex buffers.
     */
    auto WarpPipeline(const Renderer::Shader& shader) const -> Renderer::Device::PipelineDesc;

    /**
     * @brief The main texture on unit 0 with the sampler of the preset's wrap mode.
     */
    auto MainTextureBinding(const PresetState& presetState, const PerFrameContext& perFrameContext) const -> Renderer::Device::TextureBinding;

    /**
     * @brief Binds the main texture with the preset's wrap mode and draws the mesh with @a program,
     *        whose uniforms are set.
     */
    void DrawWarpMesh(const PresetState& presetState, const PerFrameContext& perFrameContext,
                      const Renderer::Shader& program);

    /**
     * @brief Initializes the vertex array and fills in static data if needed.
     *
     * The vertices will be reallocated if the grid size has changed. If either this happened,
     * or the viewport size changed, the static values will be recalculated.
     *
     * @param presetState The preset state to retrieve the configuration values from.
     */
    void InitializeMesh(const PresetState& presetState);

    /**
     * @brief Executes the per-pixel code and calculates the u/v coordinates.
     * The x/y coordinates are either a static grid or computed by the per-vertex expression.
     * @param presetState The preset state to retrieve the configuration values from.
     * @param presetPerFrameContext The per-frame context to retrieve the initial vars from.
     * @param perPixelContext The per-pixel code context to use on thread 0.
     * @param perPixelContextPool Additional per-pixel code contexts for OpenMP worker threads.
     */
    void CalculateMesh(const PresetState& presetState,
                       const PerFrameContext& perFrameContext,
                       PerPixelContext& perPixelContext,
                       const std::vector<std::unique_ptr<PerPixelContext>>& perPixelContextPool);

    /**
     * @brief Runs the part of a GPU-path program that must stay on the CPU, for every vertex
     *        in vertex order, and uploads the values it hands to the shader.
     * @param slice The statements to run.
     * @param presetState The preset state to retrieve the configuration values from.
     * @param perFrameContext The per-frame context to retrieve the initial vars from.
     * @param perPixelContext The per-pixel context the slice was lowered from.
     */
    void RunCpuSlice(const PerPixelGlslLowering::CpuSlice& slice,
                     const PresetState& presetState,
                     const PerFrameContext& perFrameContext,
                     PerPixelContext& perPixelContext);

    /**
     * @brief Uploads the grid positions, radius/angle and indices if InitializeMesh()
     *        changed them since the last upload.
     */
    void UploadStaticData();

    /**
     * @brief Draws the warp mesh with or without a warp shader.
     * If the preset doesn't use a warp shader, a default textured shader is used.
     */
    void WarpedBlit(const PresetState& presetState, const PerFrameContext& perFrameContext);

    /**
     * @brief Creates or retrieves the default warp shader.
     * @param presetState The preset state to retrieve the rendering context from.
     * @return A shared pointer to the default warp shader instance.
     */
    auto GetDefaultWarpShader(const PresetState& presetState) -> std::shared_ptr<Renderer::Shader>;

    /**
     * @brief True when this preset's per-pixel equations were compiled into the shader.
     * @param presetState The preset state holding the lowering result.
     */
    static auto UsesGpuPerPixel(const PresetState& presetState) -> bool;

    /**
     * @brief Shader cache key for the warp program this preset needs.
     *
     * On the GPU path the vertex shader carries the preset's own generated code, so it
     * cannot share the cache entry of the default warp shader.
     */
    static auto WarpShaderCacheKey(const PresetState& presetState) -> std::string;

    /**
     * @brief Writes and binds the per-frame values the generated per-pixel code reads
     *        (PerPixelUniforms, the <tt>_pm_per_pixel</tt> block).
     *
     * A no-op on the CPU path, where the same values arrive as vertex attributes.
     */
    void WritePerPixelUniforms(const PresetState& presetState,
                               const PerFrameContext& perFrameContext);

    int m_gridSizeX{}; //!< Warp mesh X resolution.
    int m_gridSizeY{}; //!< Warp mesh Y resolution.

    int m_viewportWidth{};  //!< Last known viewport width.
    int m_viewportHeight{}; //!< Last known viewport height.

    bool m_staticDataDirty{true}; //!< Grid, radius/angle or indices changed since the last upload.

    Renderer::Mesh m_warpMesh;                                                                         //!< The Warp effect mesh
    Renderer::VertexBuffer<RadiusAngle> m_radiusAngleBuffer{Renderer::VertexBufferUsage::StreamDraw};  //!< Vertex attribute buffer for radius and angle values.
    Renderer::VertexBuffer<ZoomRotWarp> m_zoomRotWarpBuffer{Renderer::VertexBufferUsage::StreamDraw};  //!< Vertex attribute buffer for zoom, roation and warp values.
    Renderer::VertexBuffer<Renderer::Point> m_centerBuffer{Renderer::VertexBufferUsage::StreamDraw};   //!< Vertex attribute buffer for center coordinate values.
    Renderer::VertexBuffer<Renderer::Point> m_distanceBuffer{Renderer::VertexBufferUsage::StreamDraw}; //!< Vertex attribute buffer for distance values.
    Renderer::VertexBuffer<Renderer::Point> m_stretchBuffer{Renderer::VertexBufferUsage::StreamDraw};  //!< Vertex attribute buffer for stretch values.

    std::shared_ptr<Renderer::Shader> m_perPixelMeshShader;                                                                  //!< Special shader which calculates the per-pixel UV coordinates.
    std::string m_perPixelMeshShaderKey;                                                                                     //!< Cache key the above was built for, so a preset switch cannot reuse the wrong program.
    std::unique_ptr<MilkdropShader> m_warpShader;                                                                            //!< The warp shader. Either preset-defined or a default shader.
    ShaderPassChain m_warpPasses{MilkdropShader::ShaderType::WarpShader};                                                    //!< Extra passes before m_warpShader (warp_nPasses).
    Renderer::Sampler m_perPixelSamplerClamp{Renderer::Device::WrapMode::ClampToEdge, Renderer::Device::FilterMode::Linear}; //!< The main texture sampler without "wrap".
    Renderer::Sampler m_perPixelSamplerRepeat{Renderer::Device::WrapMode::Repeat, Renderer::Device::FilterMode::Linear};     //!< The main texture sampler with "wrap".
};

} // namespace MilkdropPreset
} // namespace libprojectM
