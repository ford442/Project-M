/**
 * @file MeshLayers.hpp
 * @brief The [pm_ext] mesh_N_ blocks of a preset: glTF meshes drawn into the feedback image.
 */
#pragma once

#include "GltfMesh.hpp"
#include "PresetExtensions.hpp"

#include <Renderer/Device/RenderDevice.hpp>
#include <Renderer/Shader.hpp>
#include <Renderer/Texture.hpp>
#include <Renderer/UniformBlocks.hpp>

#include <array>
#include <memory>
#include <string>
#include <vector>

namespace libprojectM {
namespace MilkdropPreset {

class PerFrameContext;
class PresetState;

/**
 * @brief Loads and draws a preset's mesh layers (docs/MILK_PRESET_GUIDE.md "Mesh layers").
 *
 * All of them are drawn in one pass, into the warped image and in front of nothing but it: the pass
 * has a depth buffer of its own, which the meshes share, so they can pass through each other. A
 * layer that cannot be drawn (no file, a file GltfMesh refuses, equations that do not compile) is
 * logged and left out. One whose shader does not compile is drawn with material=flat.
 */
class MeshLayers
{
public:
    /**
     * @brief What a layer's equations set, with the values each frame starts from.
     */
    struct Placement {
        float rx{};        //!< Radians around x, after ry: positive tips the top towards the viewer.
        float ry{};        //!< Radians around the mesh's own vertical axis, first.
        float rz{};        //!< Radians around z, last: positive turns counter-clockwise.
        float tx{};        //!< Right. At tz = 0, about 1 is the edge of the picture's shorter side.
        float ty{};        //!< Up.
        float tz{};        //!< Towards the viewer, who is at 3.
        float scale{1.0F}; //!< 1: the mesh just fits the picture's shorter side.
    };

    MeshLayers();
    ~MeshLayers();

    MeshLayers(const MeshLayers&) = delete;
    auto operator=(const MeshLayers&) -> MeshLayers& = delete;

    /**
     * @brief Creates the layers and analyses their shaders. Reads no file yet.
     */
    void Load(PresetState& presetState);

    /**
     * @brief Reads the files, creates the buffers and compiles equations and shaders. Never throws for
     *        bad preset code or files.
     * @param presetState The preset's state; its texture manager knows where to look for files.
     * @param presetDirectory The directory the preset came from, searched last. Empty: none.
     */
    void Compile(PresetState& presetState, const std::string& presetDirectory);

    /** @brief See MilkdropPreset::ShaderCompilePending(). */
    [[nodiscard]] auto IsCompilePending() const -> bool;
    /** @brief See MilkdropPreset::ShaderCompileComplete(). */
    [[nodiscard]] auto IsCompileComplete() const -> bool;
    /** @brief Finishes deferred compiles. */
    void FinishCompile(PresetState& presetState);

    /** @brief Whether there is anything to draw. */
    [[nodiscard]] auto Enabled() const -> bool;

    /**
     * @brief Whether a shader reads the picture, so the caller has to provide it in Milkdrop's
     *        orientation (PresetState::mainTexture).
     */
    [[nodiscard]] auto ReadsMainTexture() const -> bool;

    /** @brief The triangles drawn per frame. */
    [[nodiscard]] auto Triangles() const -> int;

    /**
     * @brief Runs the equations and draws every layer into @a target. Opens a render pass of its own.
     * @param target The image to draw into, in display orientation. Its alpha becomes 1 where a mesh is.
     */
    void Draw(const PresetState& presetState, const PerFrameContext& perFrameContext, const std::shared_ptr<Renderer::Texture>& target);

    /**
     * @brief The vertex shader of both materials, which MilkdropShader links a mesh_N_shader_ with.
     */
    static auto VertexShader() -> std::string;

    /**
     * @brief Mesh space to clip space, for a picture of the given size.
     */
    static auto Transformation(const Placement& placement, int width, int height) -> glm::mat4;

    /**
     * @brief The rotation normals get: mesh space to the shader's, where +z points at the viewer.
     */
    static auto Rotation(const Placement& placement) -> glm::mat4;

private:
    class Layer;

    /** @brief A render target: one of the preset's images with this class's depth buffer. */
    struct Target {
        Renderer::Device::TextureHandle image;
        Renderer::Device::RenderTargetHandle target;
    };

    auto TargetFor(const Renderer::Texture& image) -> Renderer::Device::RenderTargetHandle;
    void DestroyTargets();

    Renderer::Device::IRenderDevice* m_device{&Renderer::Device::Current()}; //!< Owns the depth buffer and targets.

    std::vector<std::unique_ptr<Layer>> m_layers;
    std::shared_ptr<Renderer::Shader> m_flatShader;

    Renderer::Device::TextureHandle m_depth;
    int m_width{};
    int m_height{};
    std::array<Target, 2> m_targets{}; //!< The preset draws into two images in turn.
    bool m_targetFailed{false};        //!< The device refuses the target: nothing is drawn.
};

} // namespace MilkdropPreset
} // namespace libprojectM
