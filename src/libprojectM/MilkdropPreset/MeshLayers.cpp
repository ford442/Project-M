#include "MeshLayers.hpp"

#include "Constants.hpp"
#include "EvalRandom.hpp"
#include "MilkdropShader.hpp"
#include "PerFrameContext.hpp"
#include "PerPixelMesh.hpp"
#include "PresetState.hpp"

#include <Logging.hpp>

#include <Renderer/ShaderCache.hpp>
#include <Renderer/ShaderPrelude.hpp>
#include <Renderer/TextureManager.hpp>
#include <Renderer/VertexInput.hpp>

#include <projectm-eval.h>

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <optional>

namespace libprojectM {
namespace MilkdropPreset {

namespace Device = Renderer::Device;

namespace {

// The camera is on the z axis, where the unit sphere exactly fills the picture's shorter side: the
// tangent of its angular radius is 1 / sqrt(3 * 3 - 1).
constexpr float CameraDistance = 3.0F;
constexpr float FocalLength = 2.8284271F;
constexpr float NearPlane = 0.05F;
constexpr float FarPlane = 100.0F;

// ---- Shaders. scripts/generate_builtin_wgsl.py makes the WebGPU device's twins of them. ----

// The varyings are named like the ones the transpiler gives a preset's pixel shader.
constexpr char MeshVertexShader[] = R"(
layout(std140) uniform _pm_mesh {
    mat4 mesh_transformation;
    mat4 mesh_rotation;
};

layout(location = 0) in vec3 vertex_position;
layout(location = 1) in vec3 vertex_normal;
layout(location = 2) in vec2 vertex_texture;
layout(location = 3) in vec3 vertex_color;

out vec4 frag_COLOR;
out vec2 frag_TEXCOORD0;
out vec3 frag_TEXCOORD1;
out vec3 frag_TEXCOORD2;

void main()
{
    gl_Position = mesh_transformation * vec4(vertex_position, 1.0);
    frag_COLOR = vec4(vertex_color, 1.0);
    frag_TEXCOORD0 = vertex_texture;
    frag_TEXCOORD1 = mat3(mesh_rotation) * vertex_normal;
    // Where on the picture the fragment is, times w: the fragment shader divides.
    frag_TEXCOORD2 = vec3(0.5 * (gl_Position.w + gl_Position.x), 0.5 * (gl_Position.w - gl_Position.y), gl_Position.w);
}
)";

constexpr char MeshFlatFragmentShader[] = R"(
in vec4 frag_COLOR;
in vec3 frag_TEXCOORD1;

out vec4 color;

// An 8-bit target stores 0..1 and no NaN; a float one holds whatever it is given.
vec4 Saturated(vec4 c) {
    c = clamp(c, 0.0, 1.0);
    return mix(vec4(0.0), c, greaterThan(c, vec4(0.0)));
}

void main()
{
    // One light from the upper left, behind the viewer.
    float light = 0.3 + 0.7 * max(dot(normalize(frag_TEXCOORD1), vec3(-0.41, 0.55, 0.727)), 0.0);
    color = Saturated(vec4(frag_COLOR.rgb * light, 1.0));
}
)";

} // namespace

/**
 * @brief One mesh_N_ block.
 */
class MeshLayers::Layer
{
public:
    Layer(PresetState& presetState, const MeshLayerDesc& desc)
        : m_desc(desc)
        , m_context(projectm_eval_context_create(presetState.globalMemory, &presetState.globalRegisters))
    {
    }

    ~Layer()
    {
        DestroyBuffers();
        if (m_code != nullptr)
        {
            projectm_eval_code_destroy(m_code);
        }
        if (m_context != nullptr)
        {
            projectm_eval_context_destroy(m_context);
        }
    }

    Layer(const Layer&) = delete;
    auto operator=(const Layer&) -> Layer& = delete;

    /** @brief "mesh_0", for logs. */
    [[nodiscard]] auto Name() const -> std::string
    {
        return "mesh_" + std::to_string(m_desc.index);
    }

    void LoadShader(const ShaderTranspiler::ShaderOptions& options)
    {
        if (m_desc.material != MeshLayerDesc::Material::Shader)
        {
            return;
        }
        try
        {
            m_shader = std::make_unique<MilkdropShader>(MilkdropShader::ShaderType::MeshShader);
            m_shader->LoadCode(m_desc.shader, options);
            m_readsMain = ShaderTranspiler::MentionsMainTexture(m_desc.shader);
        }
        catch (const Renderer::ShaderException& ex)
        {
            DropShader(ex.message());
        }
    }

    void Compile(PresetState& presetState, const std::string& presetDirectory)
    {
        m_enabled = CompileEquations() && LoadFile(presetState, presetDirectory);
        if (!m_enabled)
        {
            m_shader.reset();
        }
        if (!m_shader)
        {
            return;
        }
        try
        {
            m_shader->LoadTexturesAndCompile(presetState);
        }
        catch (const Renderer::ShaderException& ex)
        {
            DropShader(ex.message());
        }
    }

    void FinishCompile(PresetState& presetState)
    {
        if (!m_shader || !m_shader->IsCompilePending())
        {
            return;
        }
        try
        {
            m_shader->FinishCompile(presetState);
        }
        catch (const Renderer::ShaderException& ex)
        {
            DropShader(ex.message());
        }
    }

    [[nodiscard]] auto Shader() const -> MilkdropShader*
    {
        return m_shader.get();
    }

    [[nodiscard]] auto Enabled() const -> bool
    {
        return m_enabled;
    }

    [[nodiscard]] auto ReadsMainTexture() const -> bool
    {
        return m_enabled && m_shader && m_readsMain;
    }

    [[nodiscard]] auto Triangles() const -> int
    {
        return m_enabled ? m_indexCount / 3 : 0;
    }

    /**
     * @brief Runs the equations for a frame.
     */
    [[nodiscard]] auto Evaluate(const PerPixelUniforms& frame) -> Placement
    {
        Placement placement;
        if (m_code == nullptr)
        {
            return placement;
        }
        const std::array<float*, 7> values{&placement.rx, &placement.ry, &placement.rz, &placement.tx, &placement.ty, &placement.tz, &placement.scale};
        for (size_t index = 0; index < values.size(); index++)
        {
            *m_placement.at(index) = static_cast<PRJM_EVAL_F>(*values.at(index));
        }
        for (size_t index = 0; index < m_scalars.size(); index++)
        {
            *m_scalars.at(index) = static_cast<PRJM_EVAL_F>(frame.scalars.at(index));
        }
        for (size_t index = 0; index < m_q.size(); index++)
        {
            *m_q.at(index) = static_cast<PRJM_EVAL_F>(frame.q.at(index));
        }
        projectm_eval_code_execute(m_code);
        for (size_t index = 0; index < values.size(); index++)
        {
            *values.at(index) = static_cast<float>(*m_placement.at(index));
        }
        return placement;
    }

    /**
     * @brief Draws the mesh into the open render pass.
     */
    void Draw(const PresetState& presetState, const PerFrameContext& perFrameContext, const PerPixelUniforms& frame, Renderer::Shader* flatShader)
    {
        const auto placement = Evaluate(frame);
        const auto transformation = Transformation(placement, presetState.renderContext.viewportSizeX, presetState.renderContext.viewportSizeY);
        const auto rotation = Rotation(placement);
        for (int column = 0; column < 4; column++)
        {
            const auto& values = transformation[column];
            if (!std::isfinite(values.x) || !std::isfinite(values.y) || !std::isfinite(values.z) || !std::isfinite(values.w))
            {
                return;
            }
        }

        auto& commands = m_device->Commands();
        Device::PipelineDesc pipeline;
        pipeline.depthStencil.depthTest = true;
        pipeline.vertexLayout.AddBuffer(0, 3, sizeof(GltfMesh::Vertex), offsetof(GltfMesh::Vertex, position))
            .AddBuffer(1, 3, sizeof(GltfMesh::Vertex), offsetof(GltfMesh::Vertex, normal))
            .AddBuffer(2, 2, sizeof(GltfMesh::Vertex), offsetof(GltfMesh::Vertex, texCoord))
            .AddBuffer(3, 3, sizeof(GltfMesh::Vertex), offsetof(GltfMesh::Vertex, color));
        if (m_shader)
        {
            m_shader->LoadVariables(presetState, perFrameContext);
            pipeline.shader = m_shader->Shader().Handle();
        }
        else
        {
            commands.SetBindGroup(Device::BindGroupDesc{}, {});
            pipeline.shader = flatShader->Handle();
        }
        Device::SetPipeline(*m_device, pipeline);
        m_uniforms.Write(Renderer::MeshUniforms{transformation, rotation});
        commands.SetVertexInput(m_vertexInput.Handle());
        commands.DrawIndexed(m_indexCount);
    }

private:
    void Refuse(const std::string& reason)
    {
        LOG_WARN("[MilkdropPreset] [pm_ext] " + Name() + " is not rendered: " + reason);
    }

    void DropShader(const std::string& reason)
    {
        LOG_WARN("[MilkdropPreset] [pm_ext] The shader of " + Name() + " does not compile; " + Name() + "_material=flat is used. " + reason);
        m_shader.reset();
    }

    auto CompileEquations() -> bool
    {
        const auto registerVariable = [this](const char* name) {
            return projectm_eval_context_register_variable(m_context, name);
        };
        SeedEvalRandom(m_context);
        m_placement = {registerVariable("rx"), registerVariable("ry"), registerVariable("rz"), registerVariable("tx"),
                       registerVariable("ty"), registerVariable("tz"), registerVariable("scale")};
        for (int bit = 0; bit < PerPixelUniforms::ScalarCount; bit++)
        {
            // "u_pp_time" is the uniform of the variable "time".
            m_scalars.at(bit) = registerVariable(PerPixelGlslLowering::ScalarUniformName(bit) + std::strlen("u_pp_"));
        }
        for (int index = 0; index < QVarCount; index++)
        {
            m_q.at(index) = registerVariable(("q" + std::to_string(index + 1)).c_str());
        }

        const auto& code = m_desc.perFrameCode;
        if (std::all_of(code.begin(), code.end(), [](unsigned char character) { return std::isspace(character) != 0; }))
        {
            return true;
        }
        m_code = projectm_eval_code_compile(m_context, code.c_str());
        if (m_code == nullptr)
        {
            int line{};
            int column{};
            const auto* message = projectm_eval_get_error(m_context, &line, &column);
            Refuse(std::string("its per_frame code does not compile: ") + (message != nullptr ? message : "unknown error"));
            return false;
        }
        return true;
    }

    auto LoadFile(const PresetState& presetState, const std::string& presetDirectory) -> bool
    {
        std::optional<GltfMesh> mesh;
        std::string error;
        if (const auto path = presetState.renderContext.textureManager->FindFile(m_desc.file))
        {
            mesh = GltfMesh::Load(*path, error);
        }
        else if (!presetDirectory.empty())
        {
            mesh = GltfMesh::Load(presetDirectory + m_desc.file, error);
        }
        else
        {
            error = "it is in none of the texture directories";
        }
        if (!mesh)
        {
            Refuse(m_desc.file + ": " + error + ".");
            return false;
        }

        DestroyBuffers();
        m_vertices = m_device->CreateBuffer({Device::BufferKind::Vertex, mesh->vertices.size() * sizeof(GltfMesh::Vertex), Device::BufferUsage::StaticDraw},
                                            mesh->vertices.data());
        m_indices = m_device->CreateBuffer({Device::BufferKind::Index, mesh->indices.size() * sizeof(uint32_t), Device::BufferUsage::StaticDraw},
                                           mesh->indices.data());
        m_indexCount = static_cast<int>(mesh->indices.size());
        Device::VertexInputDesc input;
        std::fill_n(input.vertexBuffers.begin(), 4, m_vertices);
        input.indexBuffer = m_indices;
        m_vertexInput.Set(input);
        return true;
    }

    void DestroyBuffers()
    {
        m_device->DestroyBuffer(m_vertices);
        m_device->DestroyBuffer(m_indices);
        m_vertices = {};
        m_indices = {};
        m_indexCount = 0;
    }

    Device::IRenderDevice* m_device{&Device::Current()}; //!< Owns the buffers.

    MeshLayerDesc m_desc;
    bool m_enabled{false};
    std::unique_ptr<MilkdropShader> m_shader; //!< Null: material=flat.
    bool m_readsMain{false};

    projectm_eval_context* m_context{};
    projectm_eval_code* m_code{};
    std::array<PRJM_EVAL_F*, 7> m_placement{};
    std::array<PRJM_EVAL_F*, PerPixelUniforms::ScalarCount> m_scalars{};
    std::array<PRJM_EVAL_F*, QVarCount> m_q{};

    Device::BufferHandle m_vertices;
    Device::BufferHandle m_indices;
    int m_indexCount{};
    Renderer::VertexInput m_vertexInput;
    Renderer::UniformBlockWriter m_uniforms;
};

MeshLayers::MeshLayers() = default;

MeshLayers::~MeshLayers()
{
    DestroyTargets();
}

auto MeshLayers::VertexShader() -> std::string
{
    return std::string(Renderer::kShaderPrelude) + MeshVertexShader;
}

auto MeshLayers::Rotation(const Placement& placement) -> glm::mat4
{
    auto rotation = glm::rotate(glm::mat4(1.0F), placement.rz, glm::vec3(0.0F, 0.0F, 1.0F));
    rotation = glm::rotate(rotation, placement.rx, glm::vec3(1.0F, 0.0F, 0.0F));
    rotation = glm::rotate(rotation, placement.ry, glm::vec3(0.0F, 1.0F, 0.0F));
    // A negative scale turns the mesh inside out, and its normals with it.
    return placement.scale < 0.0F ? glm::scale(rotation, glm::vec3(-1.0F)) : rotation;
}

auto MeshLayers::Transformation(const Placement& placement, int width, int height) -> glm::mat4
{
    const auto shorter = static_cast<float>(std::min(width, height));
    glm::mat4 projection(0.0F);
    projection[0][0] = FocalLength * shorter / static_cast<float>(width);
    projection[1][1] = FocalLength * shorter / static_cast<float>(height);
    projection[2][2] = (FarPlane + NearPlane) / (NearPlane - FarPlane);
    projection[2][3] = -1.0F;
    projection[3][2] = 2.0F * FarPlane * NearPlane / (NearPlane - FarPlane);

    const auto place = glm::translate(glm::mat4(1.0F), glm::vec3(placement.tx, placement.ty, placement.tz - CameraDistance));
    return projection * place * Rotation(placement) * glm::scale(glm::mat4(1.0F), glm::vec3(std::abs(placement.scale)));
}

void MeshLayers::Load(PresetState& presetState)
{
    m_layers.clear();
    for (const auto& desc : presetState.extensions.meshes)
    {
        m_layers.push_back(std::make_unique<Layer>(presetState, desc));
        m_layers.back()->LoadShader(presetState.ShaderOptions());
    }
}

void MeshLayers::Compile(PresetState& presetState, const std::string& presetDirectory)
{
    for (auto& layer : m_layers)
    {
        layer->Compile(presetState, presetDirectory);
    }
    if (!Enabled())
    {
        return;
    }

    // Compiled for shader materials too: a layer falls back to it when its shader fails.
    auto& cache = *presetState.renderContext.shaderCache;
    constexpr const char* key = "milkdrop_mesh_flat";
    m_flatShader = cache.Get(key);
    if (!m_flatShader)
    {
        m_flatShader = std::make_shared<Renderer::Shader>();
        m_flatShader->CompileProgram(VertexShader(), std::string(Renderer::kShaderPrelude) + MeshFlatFragmentShader, {});
        cache.Insert(key, m_flatShader);
    }
}

auto MeshLayers::IsCompilePending() const -> bool
{
    return std::any_of(m_layers.begin(), m_layers.end(), [](const auto& layer) { return layer->Shader() != nullptr && layer->Shader()->IsCompilePending(); });
}

auto MeshLayers::IsCompileComplete() const -> bool
{
    return std::all_of(m_layers.begin(), m_layers.end(), [](const auto& layer) { return layer->Shader() == nullptr || layer->Shader()->IsCompileComplete(); });
}

void MeshLayers::FinishCompile(PresetState& presetState)
{
    for (auto& layer : m_layers)
    {
        layer->FinishCompile(presetState);
    }
}

auto MeshLayers::Enabled() const -> bool
{
    return !m_targetFailed && std::any_of(m_layers.begin(), m_layers.end(), [](const auto& layer) { return layer->Enabled(); });
}

auto MeshLayers::ReadsMainTexture() const -> bool
{
    return std::any_of(m_layers.begin(), m_layers.end(), [](const auto& layer) { return layer->ReadsMainTexture(); });
}

auto MeshLayers::Triangles() const -> int
{
    int triangles{0};
    for (const auto& layer : m_layers)
    {
        triangles += m_targetFailed ? 0 : layer->Triangles();
    }
    return triangles;
}

void MeshLayers::DestroyTargets()
{
    for (auto& target : m_targets)
    {
        m_device->DestroyRenderTarget(target.target);
        target = {};
    }
    m_device->DestroyTexture(m_depth);
    m_depth = {};
}

auto MeshLayers::TargetFor(const Renderer::Texture& image) -> Device::RenderTargetHandle
{
    if (m_width != image.Width() || m_height != image.Height() || !m_depth.Valid())
    {
        DestroyTargets();
        m_width = image.Width();
        m_height = image.Height();
        Device::TextureDesc desc;
        desc.width = m_width;
        desc.height = m_height;
        desc.format = Device::TextureFormat::Depth24;
        desc.sampling = Device::TextureSampling{Device::FilterMode::Nearest, Device::WrapMode::ClampToEdge};
        m_depth = m_device->CreateTexture(desc, nullptr);
    }

    for (auto& target : m_targets)
    {
        if (target.target.Valid() && target.image == image.Handle())
        {
            return target.target;
        }
    }
    auto free = std::find_if(m_targets.begin(), m_targets.end(), [](const Target& target) { return !target.target.Valid(); });
    if (free == m_targets.end())
    {
        free = m_targets.begin();
        m_device->DestroyRenderTarget(free->target);
    }

    Device::RenderTargetDesc desc;
    desc.color.at(0) = image.Handle();
    desc.depth = m_depth;
    desc.label = "mesh layers";
    free->image = image.Handle();
    free->target = m_device->CreateRenderTarget(desc);
    if (!m_device->ValidateRenderTarget(free->target).complete)
    {
        LOG_WARN("[MilkdropPreset] [pm_ext] The device cannot draw into the image with a depth buffer: mesh layers are not rendered.");
        m_targetFailed = true;
    }
    return free->target;
}

void MeshLayers::Draw(const PresetState& presetState, const PerFrameContext& perFrameContext, const std::shared_ptr<Renderer::Texture>& target)
{
    if (!Enabled() || !target)
    {
        return;
    }
    const auto renderTarget = TargetFor(*target);
    if (m_targetFailed)
    {
        return;
    }

    const auto frame = PerPixelMesh::PerFrameValues(presetState, perFrameContext);
    auto& commands = m_device->Commands();
    commands.BeginRenderPass({.target = renderTarget, .viewport = Device::Rect{0, 0, m_width, m_height}, .label = "mesh layers"});
    commands.Clear(Device::ClearDepth);
    for (auto& layer : m_layers)
    {
        if (layer->Enabled())
        {
            layer->Draw(presetState, perFrameContext, frame, m_flatShader.get());
        }
    }
    commands.EndRenderPass();
}

} // namespace MilkdropPreset
} // namespace libprojectM
