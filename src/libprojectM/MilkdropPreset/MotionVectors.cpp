#include "MotionVectors.hpp"

#include "MilkdropStaticShaders.hpp"

#include <Renderer/Device/RenderDevice.hpp>
#include <Renderer/LineRenderer.hpp>
#include <Renderer/ShaderCache.hpp>
#include <Renderer/TextureManager.hpp>
#include <Renderer/UniformBlocks.hpp>
#include <Utils.hpp>

#include <algorithm>
#include <limits>

namespace libprojectM {
namespace MilkdropPreset {

namespace {

// Follows LineRenderer's PlaceSegment(). PresetMotionVectorsVertexShaderGlsl330.vert is its counterpart for
// LineMode::Classic.
constexpr char MotionVectorVertexMain[] = R"(
layout(location = 0) in vec2 vector_origin; // 0..1 from the top left corner

uniform sampler2D warp_coordinates;

void main()
{
    // Reverse propagation using the u/v texture written in the previous frame, which is upside down.
    vec2 trail = texture(warp_coordinates, vec2(vector_origin.x, 1.0 - vector_origin.y)).xy - vector_origin;
    trail *= line_motion.x;

    // Enforce the minimum trail length.
    float trail_length = length(trail);
    if (!(trail_length > line_motion.y))
    {
        trail = trail_length > 0.00000001 ? trail * (line_motion.y / trail_length) : vec2(line_motion.y);
    }

    // The picture is drawn top-down here, which is bottom-up in OpenGL.
    vec2 from = vector_origin * line_canvas.xy;
    vec2 to = (vector_origin + trail) * line_canvas.xy;
    PlaceSegment(from, to, from, to, line_color, line_color);
}
)";

/**
 * @brief The shortest line, 0..1 of the canvas: a bit more than one pixel. Shorter ones all but vanish
 *        when they are smoothed.
 */
auto MinimumLength(const Renderer::RenderContext& context) -> float
{
    float const inverseWidth = 1.25f / static_cast<float>(context.viewportSizeX);
    float const inverseHeight = 1.25f / static_cast<float>(context.viewportSizeY);
    return sqrtf(inverseWidth * inverseWidth + inverseHeight * inverseHeight);
}

} // namespace

MotionVectors::MotionVectors(PresetState& presetState)
    : m_presetState(presetState)
    , m_motionVectorMesh(Renderer::VertexBufferUsage::StreamDraw)
{
    m_motionVectorMesh.SetRenderPrimitiveType(Renderer::Mesh::PrimitiveType::Lines);
}

MotionVectors::~MotionVectors()
{
    m_device->DestroyBuffer(m_originBuffer);
}

void MotionVectors::Draw(const PerFrameContext& presetPerFrameContext, const std::shared_ptr<Renderer::Texture>& motionTexture)
{
    // Don't draw if invisible.
    if (*presetPerFrameContext.mv_a < 0.0001f)
    {
        return;
    }

    int countX = Utils::SaturatingToInt(*presetPerFrameContext.mv_x, 0, std::numeric_limits<int>::max());
    int countY = Utils::SaturatingToInt(*presetPerFrameContext.mv_y, 0, std::numeric_limits<int>::max());

    if (countX <= 0 || countY <= 0)
    {
        return;
    }

    float divertX = static_cast<float>(*presetPerFrameContext.mv_x) - static_cast<float>(countX);
    float divertY = static_cast<float>(*presetPerFrameContext.mv_y) - static_cast<float>(countY);

    if (countX > 64)
    {
        countX = 64;
        divertX = 0.0f;
    }
    if (countY > 48)
    {
        countY = 48;
        divertY = 0.0f;
    }

    auto const divertX2 = static_cast<float>(*presetPerFrameContext.mv_dx);
    auto const divertY2 = static_cast<float>(*presetPerFrameContext.mv_dy);

    // Clamp X/Y diversions to 0..1
    divertX = std::min(1.0f, std::max(0.0f, divertX));
    divertY = std::min(1.0f, std::max(0.0f, divertY));

    const auto fillAxis = [](std::vector<float>& positions, int count, float divert, float offset) {
        positions.clear();
        for (int index = 0; index < count; index++)
        {
            float const position = (static_cast<float>(index) + 0.25f) / (static_cast<float>(count) + divert + 0.25f - 1.0f) + offset;
            if (position > 0.0001f && position < 0.9999f)
            {
                positions.push_back(position);
            }
        }
    };
    fillAxis(m_grid.columns, countX, divertX, divertX2);
    fillAxis(m_grid.rows, countY, divertY, -divertY2);
    m_grid.columnCount = countX;

    const Renderer::Color color(static_cast<float>(*presetPerFrameContext.mv_r),
                                static_cast<float>(*presetPerFrameContext.mv_g),
                                static_cast<float>(*presetPerFrameContext.mv_b),
                                static_cast<float>(*presetPerFrameContext.mv_a));
    const auto lengthMultiplier = static_cast<float>(*presetPerFrameContext.mv_l);
    if (m_presetState.renderContext.lineMode == Renderer::LineMode::Classic)
    {
        DrawClassic(color, lengthMultiplier, motionTexture);
    }
    else
    {
        DrawSmooth(color, lengthMultiplier, motionTexture);
    }
}

void MotionVectors::DrawSmooth(const Renderer::Color& color, float lengthMultiplier, const std::shared_ptr<Renderer::Texture>& motionTexture)
{
    m_origins.clear();
    for (const float row : m_grid.rows)
    {
        for (const float column : m_grid.columns)
        {
            m_origins.emplace_back(column, row);
        }
    }
    if (m_origins.empty())
    {
        return;
    }

    const Renderer::Device::BufferDesc desc{Renderer::Device::BufferKind::Vertex, m_origins.size() * sizeof(Renderer::Point), Renderer::Device::BufferUsage::StreamDraw};
    if (m_originBuffer.Valid())
    {
        m_device->UpdateBuffer(m_originBuffer, desc, m_origins.data());
    }
    else
    {
        m_originBuffer = m_device->CreateBuffer(desc, m_origins.data());
        Renderer::Device::VertexInputDesc input;
        input.vertexBuffers[0] = m_originBuffer;
        m_originInput.Set(input);
    }

    const auto shader = GetShader();
    Renderer::Device::PipelineDesc pipeline;
    pipeline.shader = shader->Handle();
    pipeline.topology = Renderer::Device::PrimitiveType::TriangleStrip;
    pipeline.vertexLayout.AddInstanceBuffer(0, 2, static_cast<uint32_t>(sizeof(Renderer::Point)));
    pipeline.WithBlend(Renderer::Device::BlendState::Alpha());
    Renderer::Device::SetPipeline(*m_device, pipeline);

    const auto& context = m_presetState.renderContext;
    auto uniforms = Renderer::LineRenderer::Uniforms(context, 1.0f);
    uniforms.motion = {lengthMultiplier, MinimumLength(context) * Renderer::LineRenderer::Scale(context), 0.0f, 0.0f};
    uniforms.color = {color.R(), color.G(), color.B(), color.A()};
    m_uniforms.Write(uniforms);

    Renderer::Device::BindGroupDesc group;
    group.AddTexture(motionTexture->Binding(0, m_sampler.get()));
    auto& commands = m_device->Commands();
    commands.SetBindGroup(group, {});
    commands.SetVertexInput(m_originInput.Handle());
    commands.DrawInstanced(0, 4, static_cast<int>(m_origins.size()));
}

void MotionVectors::DrawClassic(const Renderer::Color& color, float lengthMultiplier, const std::shared_ptr<Renderer::Texture>& motionTexture)
{
    m_motionVectorMesh.SetVertexCount(static_cast<uint32_t>(m_grid.columnCount + 1) * 2); // columnCount + 1 lines for each grid row, 2 vertices each.
    m_motionVectorMesh.SetConstantColor(color);

    auto shader = GetClassicShader();
    auto pipeline = m_motionVectorMesh.Pipeline(*shader, Renderer::Device::BlendState::Alpha());
    pipeline.raster.lineSmooth = true;
    Renderer::Device::SetPipeline(pipeline);
    m_uniforms.Write(Renderer::MotionVectorUniforms{PresetState::orthogonalProjection,
                                                    lengthMultiplier,
                                                    MinimumLength(m_presetState.renderContext)});

    Renderer::Device::BindGroupDesc group;
    group.AddTexture(motionTexture->Binding(0, m_sampler.get()));
    Renderer::Device::Commands().SetBindGroup(group, {});

    auto& lineVertices = m_motionVectorMesh.Vertices();

    for (const float row : m_grid.rows)
    {
        size_t vertex = 0;
        for (const float column : m_grid.columns)
        {
            lineVertices[vertex + 1] = lineVertices[vertex] = {column, row};
            vertex += 2;
        }

        // Draw a row of lines.
        m_motionVectorMesh.Update();
        m_motionVectorMesh.Draw();
    }
}

auto MotionVectors::GetShader() -> std::shared_ptr<Renderer::Shader>
{
    auto shader = m_shader.lock();
    if (!shader)
    {
        shader = m_presetState.renderContext.shaderCache->Get("milkdrop_motion_vectors");
    }
    if (!shader)
    {
        // First use, compile and cache.
        shader = Renderer::LineRenderer::CompileShader(MotionVectorVertexMain, Renderer::Device::BindGroupLayoutDesc{}.AddTexture("warp_coordinates", 0));
        m_presetState.renderContext.shaderCache->Insert("milkdrop_motion_vectors", shader);
    }
    m_shader = shader;
    return shader;
}

auto MotionVectors::GetClassicShader() -> std::shared_ptr<Renderer::Shader>
{
    auto shader = m_classicShader.lock();
    if (!shader)
    {
        shader = m_presetState.renderContext.shaderCache->Get("milkdrop_motion_vectors_classic");
    }
    if (!shader)
    {
        auto staticShaders = libprojectM::MilkdropPreset::MilkdropStaticShaders::Get();

        shader = std::make_shared<Renderer::Shader>();
        shader->CompileProgram(staticShaders->GetPresetMotionVectorsVertexShader(),
                               staticShaders->GetUntexturedDrawFragmentShader(),
                               Renderer::Device::BindGroupLayoutDesc{}.AddTexture("warp_coordinates", 0));

        m_presetState.renderContext.shaderCache->Insert("milkdrop_motion_vectors_classic", shader);
    }
    m_classicShader = shader;
    return shader;
}

} // namespace MilkdropPreset
} // namespace libprojectM
