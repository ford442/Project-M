#include "FinalComposite.hpp"

#include "PresetState.hpp"

#include <Logging.hpp>
#include <OpenMpConfig.hpp>
#include <Renderer/Device/RenderDevice.hpp>

#include <cstddef>

#ifdef PRJM_ENABLE_OPENMP
#include <omp.h>
#endif

namespace libprojectM {
namespace MilkdropPreset {

// NOLINTNEXTLINE(bugprone-throwing-static-initialization): a literal; std::bad_alloc at load time ends the process anyway.
static std::string const defaultCompositeShader = "shader_body\n{\nret = tex2D(sampler_main, uv).xyz;\n}";

FinalComposite::FinalComposite()
    : m_compositeMesh(Renderer::VertexBufferUsage::StreamDraw, true, true)
{
    m_compositeMesh.SetRenderPrimitiveType(Renderer::Mesh::PrimitiveType::Triangles);

    // Add attribute array for radius and angle information to the mesh (CompositePipeline()).
    m_compositeMesh.SetVertexBuffer(3, m_radiusAngle.Handle());
    m_radiusAngle.Resize(vertexCount);

    // Pre-allocate vertex and index buffers
    m_compositeMesh.SetVertexCount(vertexCount);
    m_compositeMesh.Indices().Resize(indexCount);
    m_compositeMesh.Update();
}

auto FinalComposite::CompositePipeline(const Renderer::Shader& shader) const -> Renderer::Device::PipelineDesc
{
    auto desc = m_compositeMesh.Pipeline(shader, Renderer::Device::BlendState::Replace());
    Renderer::VertexBuffer<Renderer::Point>::AddToLayout(desc.vertexLayout, 3);
    return desc;
}

void FinalComposite::LoadCompositeShader(const PresetState& presetState)
{
    LoadCompositeShader(presetState, std::nullopt);
}

void FinalComposite::LoadCompositeShader(const PresetState& presetState, std::optional<PreparedMilkdropShader> prepared)
{
    if (presetState.compositeShaderVersion > 0)
    {
        if (!prepared)
        {
            prepared.emplace();
            prepared->source = SelectCompositeShaderSource(presetState.compositeShader, presetState.ShaderOptions());
        }
        m_compositeShader = std::make_unique<MilkdropShader>(MilkdropShader::ShaderType::CompositeShader);
        m_compositeShader->LoadPrepared(std::move(*prepared));
    }
    else
    {
        // Video echo OR gamma adjustment with random hue.
        m_videoEcho = std::make_unique<VideoEcho>(presetState);
        if (presetState.brighten ||
            presetState.darken ||
            presetState.solarize ||
            presetState.invert)
        {
            m_filters = std::make_unique<Filters>(presetState);
        }
    }
}

auto FinalComposite::SelectCompositeShaderSource(const std::string& compositeShader, const ShaderTranspiler::ShaderOptions& options) -> MilkdropShaderSource
{
    if (compositeShader.empty())
    {
        LOG_DEBUG("[FinalComposite] No composite shader code in preset, loading default.");
        return MilkdropShader::AnalyzeCode(MilkdropShader::ShaderType::CompositeShader, defaultCompositeShader);
    }

    try
    {
        auto source = MilkdropShader::AnalyzeCode(MilkdropShader::ShaderType::CompositeShader, compositeShader, options);
        LOG_DEBUG("[FinalComposite] Successfully loaded composite shader code.");
        return source;
    }
    catch (const Renderer::ShaderException& ex)
    {
        LOG_WARN("[FinalComposite] Error loading composite warp shader code: " + ex.message() + " - Using fallback shader.");

        // Fall back to default shader
        return MilkdropShader::AnalyzeCode(MilkdropShader::ShaderType::CompositeShader, defaultCompositeShader);
    }
}

void FinalComposite::LoadCompositePasses(const PresetState& presetState)
{
    m_compositePasses.Clear();
    if (!m_compositeShader || presetState.compositePassShaders.empty())
    {
        return;
    }
    if (!m_compositeShader->ReferencesLastPass())
    {
        // Their output would go unused.
        LOG_WARN("[FinalComposite] comp_nPasses is set, but the composite shader never samples sampler_lastpass; skipping the extra passes.");
        return;
    }

    try
    {
        m_compositePasses.Load(presetState.compositePassShaders, presetState.ShaderOptions());
    }
    catch (const Renderer::ShaderException& ex)
    {
        LOG_ERROR("[FinalComposite] Error loading composite pass shader code: " + ex.message());
        m_compositePasses.Clear();
        // Compiled when the preset is initialized, with the rest.
        m_compositeShader = std::make_unique<MilkdropShader>(MilkdropShader::ShaderType::CompositeShader);
        m_compositeShader->LoadCode(defaultCompositeShader);
    }
}

auto FinalComposite::CompositePassCount() const -> int
{
    return m_compositePasses.Count();
}

void FinalComposite::CompileCompositeShader(PresetState& presetState)
{
    if (m_compositeShader)
    {
        try
        {
            // The composite shader first, as in PerPixelMesh::CompileWarpShader().
            m_compositeShader->LoadTexturesAndCompile(presetState);
            m_compositePasses.Compile(presetState);
            m_compositeShader->SetPassIndex(m_compositePasses.Count());
            if (!m_compositeShader->IsCompilePending())
            {
                LOG_DEBUG("[FinalComposite] Successfully compiled composite shader code.");
            }
        }
        catch (Renderer::ShaderException& ex)
        {
            FallBackToDefaultCompositeShader(presetState, ex.message());
        }
    }
}

auto FinalComposite::IsCompositeShaderCompilePending() const -> bool
{
    return m_compositeShader && (m_compositeShader->IsCompilePending() || m_compositePasses.IsCompilePending());
}

auto FinalComposite::IsCompositeShaderCompileComplete() const -> bool
{
    return !m_compositeShader || (m_compositeShader->IsCompileComplete() && m_compositePasses.IsCompileComplete());
}

void FinalComposite::FinishCompositeShader(PresetState& presetState)
{
    if (!IsCompositeShaderCompilePending())
    {
        return;
    }

    try
    {
        m_compositeShader->FinishCompile(presetState);
        m_compositePasses.FinishCompile(presetState);
        LOG_DEBUG("[FinalComposite] Successfully compiled composite shader code.");
    }
    catch (Renderer::ShaderException& ex)
    {
        FallBackToDefaultCompositeShader(presetState, ex.message());
    }
}

void FinalComposite::FallBackToDefaultCompositeShader(PresetState& presetState, const std::string& reason)
{
    LOG_WARN("[FinalComposite] Error compiling composite shader code - Using fallback shader. " + reason);

    // Fall back to default shader, which has no extra passes.
    m_compositePasses.Clear();
    m_compositeShader = std::make_unique<MilkdropShader>(MilkdropShader::ShaderType::CompositeShader);
    m_compositeShader->LoadCode(defaultCompositeShader);
    m_compositeShader->LoadTexturesAndCompile(presetState);
}

void FinalComposite::Draw(const PresetState& presetState, const PerFrameContext& perFrameContext)
{
    if (m_compositeShader)
    {
        InitializeMesh(presetState);
        ApplyHueShaderColors(presetState);

        // Extra passes (comp_nPasses) draw the same mesh into their own targets first.
        m_compositeShader->SetLastPassTexture(m_compositePasses.Render(presetState, perFrameContext, [this](MilkdropShader& pass) {
            Renderer::Device::SetPipeline(CompositePipeline(pass.Shader()));
            m_compositeMesh.Draw(); }, presetState.compositePassTargets));

        // Render the grid, no blending.
        m_compositeShader->LoadVariables(presetState, perFrameContext);

        Renderer::Device::SetPipeline(CompositePipeline(m_compositeShader->Shader()));
        m_compositeMesh.Draw();
    }
    else
    {
        // Apply old-school filters
        m_videoEcho->Draw();
        // The echo and the gamma passes add up, and the filters read the target as 0..1.
        m_saturate.Draw(presetState);
        if (m_filters)
        {
            m_filters->Draw();
        }
    }
}

auto FinalComposite::HasCompositeShader() const -> bool
{
    return m_compositeShader != nullptr;
}

void FinalComposite::InitializeMesh(const PresetState& presetState)
{
    if (m_viewportWidth == presetState.renderContext.viewportSizeX &&
        m_viewportHeight == presetState.renderContext.viewportSizeY)
    {
        return;
    }

    float const halfTexelWidth = 0.5f / static_cast<float>(presetState.renderContext.viewportSizeX);
    float const halfTexelHeight = 0.5f / static_cast<float>(presetState.renderContext.viewportSizeY);

    float const dividedByX = 1.0f / static_cast<float>(compositeGridWidth - 2);
    float const dividedByY = 1.0f / static_cast<float>(compositeGridHeight - 2);

    constexpr float PI = 3.1415926535898f;

    auto& vertices = m_compositeMesh.Vertices();
    auto& uvs = m_compositeMesh.UVs();

#ifdef PRJM_ENABLE_OPENMP
#pragma omp parallel for schedule(static) if ((compositeGridWidth * compositeGridHeight) >= libprojectM::OpenMp::kMinPerPixelMeshVerts)
#endif
    for (int gridY = 0; gridY < compositeGridHeight; gridY++)
    {
        int const gridY2 = gridY - gridY / (compositeGridHeight / 2);
        float const v = SquishToCenter(static_cast<float>(gridY2) * dividedByY, 3.0f);
        float const sy = -(v * 2.0f - 1.0f);

        for (int gridX = 0; gridX < compositeGridWidth; gridX++)
        {
            int const gridX2 = gridX - gridX / (compositeGridWidth / 2);
            float const u = SquishToCenter(static_cast<float>(gridX2) * dividedByX, 3.0f);
            float const sx = u * 2.0f - 1.0f;

            const size_t vertexIndex = gridX + gridY * compositeGridWidth;

            vertices[vertexIndex] = {sx, sy};

            float rad{};
            float ang{};
            UvToMathSpace(presetState.renderContext.aspectX,
                          presetState.renderContext.aspectY,
                          u, v, rad, ang);

            // fix-ups:
            if (gridX == compositeGridWidth / 2 - 1)
            {
                if (gridY < compositeGridHeight / 2 - 1)
                {
                    ang = PI * 1.5f;
                }
                else if (gridY == compositeGridHeight / 2 - 1)
                {
                    ang = PI * 1.25f;
                }
                else if (gridY == compositeGridHeight / 2)
                {
                    ang = PI * 0.75f;
                }
                else
                {
                    ang = PI * 0.5f;
                }
            }
            else if (gridX == compositeGridWidth / 2)
            {
                if (gridY < compositeGridHeight / 2 - 1)
                {
                    ang = PI * 1.5f;
                }
                else if (gridY == compositeGridHeight / 2 - 1)
                {
                    ang = PI * 1.75f;
                }
                else if (gridY == compositeGridHeight / 2)
                {
                    ang = PI * 0.25f;
                }
                else
                {
                    ang = PI * 0.5f;
                }
            }
            else if (gridY == compositeGridHeight / 2 - 1)
            {
                if (gridX < compositeGridWidth / 2 - 1)
                {
                    ang = PI * 1.0f;
                }
                else
                {
                    ang = PI * 2.0f;
                }
            }
            else if (gridY == compositeGridHeight / 2)
            {
                if (gridX < compositeGridWidth / 2 - 1)
                {
                    ang = PI * 1.0f;
                }
                else
                {
                    ang = PI * 0.0f;
                }
            }
            uvs[vertexIndex] = {u + halfTexelWidth,
                                v + halfTexelHeight};

            m_radiusAngle[vertexIndex] = {rad, ang};
        }
    }

    // build index list for final composite blit -
    // order should be friendly for interpolation of 'ang' value!
    auto& indices = m_compositeMesh.Indices();
    int currentIndex = 0;
    for (int gridY = 0; gridY < compositeGridHeight - 1; gridY++)
    {
        if (gridY == compositeGridHeight / 2 - 1)
        {
            continue;
        }

        for (int gridX = 0; gridX < compositeGridWidth - 1; gridX++)
        {
            if (gridX == compositeGridWidth / 2 - 1)
            {
                continue;
            }

            bool const leftHalf = (gridX < compositeGridWidth / 2);
            bool const topHalf = (gridY < compositeGridHeight / 2);
            bool const center4 = ((gridX == compositeGridWidth / 2) &&
                                  (gridY == compositeGridHeight / 2));

            if ((static_cast<int>(leftHalf) + static_cast<int>(topHalf) + static_cast<int>(center4)) % 2 == 1)
            {
                indices[currentIndex + 0] = gridY * compositeGridWidth + gridX;
                indices[currentIndex + 1] = gridY * compositeGridWidth + gridX + 1;
                indices[currentIndex + 2] = (gridY + 1) * compositeGridWidth + gridX + 1;
                indices[currentIndex + 3] = (gridY + 1) * compositeGridWidth + gridX + 1;
                indices[currentIndex + 4] = (gridY + 1) * compositeGridWidth + gridX;
                indices[currentIndex + 5] = gridY * compositeGridWidth + gridX;
            }
            else
            {
                indices[currentIndex + 0] = (gridY + 1) * compositeGridWidth + (gridX);
                indices[currentIndex + 1] = (gridY) *compositeGridWidth + (gridX);
                indices[currentIndex + 2] = (gridY) *compositeGridWidth + (gridX + 1);
                indices[currentIndex + 3] = (gridY) *compositeGridWidth + (gridX + 1);
                indices[currentIndex + 4] = (gridY + 1) * compositeGridWidth + (gridX + 1);
                indices[currentIndex + 5] = (gridY + 1) * compositeGridWidth + (gridX);
            }

            currentIndex += 6;
        }
    }

    // Update mesh geometry and indices.
    m_compositeMesh.Update();
    m_radiusAngle.Update();

    // Without this the size check above never matched and the mesh was rebuilt and
    // re-uploaded on every frame (PerPixelMesh and Filters already store theirs).
    m_viewportWidth = presetState.renderContext.viewportSizeX;
    m_viewportHeight = presetState.renderContext.viewportSizeY;
    s_meshRebuildCount.fetch_add(1, std::memory_order_relaxed);
}

auto FinalComposite::MeshRebuildCount() -> uint64_t
{
    return s_meshRebuildCount.load(std::memory_order_relaxed);
}

float FinalComposite::SquishToCenter(float x, float exponent)
{
    if (x > 0.5f)
    {
        return powf(x * 2.0f - 1.0f, exponent) * 0.5f + 0.5f;
    }

    return (1.0f - powf(1.0f - x * 2.0f, exponent)) * 0.5f;
}

void FinalComposite::UvToMathSpace(float aspectX, float aspectY,
                                   float u, float v, float& rad, float& ang)
{
    // (screen space = -1..1 on both axes; corresponds to UV space)
    // uv space = [0..1] on both axes
    // "math" space = what the preset authors are used to:
    //      upper left = [0,0]
    //      bottom right = [1,1]
    //      rad == 1 at corners of screen
    //      ang == 0 at three o'clock, and increases counter-clockwise (to 6.28).
    float const px = (u * 2.0f - 1.0f) * aspectX; // probably 1.0
    float const py = (v * 2.0f - 1.0f) * aspectY; // probably <1

    rad = sqrtf(px * px + py * py) / sqrtf(aspectX * aspectX + aspectY * aspectY);
    ang = atan2f(py, px);
    if (ang < 0)
    {
        ang += 6.2831853071796f;
    }
}

void FinalComposite::ApplyHueShaderColors(const PresetState& presetState)
{
    std::array<std::array<float, 3>, 4> shade = {{{1.0f, 1.0f, 1.0f},
                                                  {1.0f, 1.0f, 1.0f},
                                                  {1.0f, 1.0f, 1.0f},
                                                  {1.0f, 1.0f, 1.0f}}};

    for (int i = 0; i < 4; i++)
    {
        auto const indexFloat = static_cast<float>(i);
        shade[i][0] = 0.6f + 0.3f * sinf(presetState.renderContext.time * 30.0f * 0.0143f + 3 + indexFloat * 21 + presetState.hueRandomOffsets[3]);
        shade[i][1] = 0.6f + 0.3f * sinf(presetState.renderContext.time * 30.0f * 0.0107f + 1 + indexFloat * 13 + presetState.hueRandomOffsets[1]);
        shade[i][2] = 0.6f + 0.3f * sinf(presetState.renderContext.time * 30.0f * 0.0129f + 6 + indexFloat * 9 + presetState.hueRandomOffsets[2]);

        float const max = std::max(shade[i][0], std::max(shade[i][1], shade[i][2]));

        for (int k = 0; k < 3; k++)
        {
            shade[i][k] /= max;
            shade[i][k] = 0.5f + 0.5f * shade[i][k];
        }
    }

    // Interpolate and apply to all grid vertices.
    auto& vertices = m_compositeMesh.Vertices();
    auto& colors = m_compositeMesh.Colors();

    // All (gridX, gridY) pairs are independent: vertexIndex = gridX + gridY*width is unique,
    // reads are from vertices[] (read-only here) and shade[] (read-only), writes only to
    // colors[vertexIndex]. collapse(2) distributes 32×64 = 2048 iterations across threads.
#ifdef PRJM_ENABLE_OPENMP
#pragma omp parallel for collapse(2) schedule(static) if ((compositeGridWidth * compositeGridHeight) >= libprojectM::OpenMp::kMinPerPixelMeshVerts)
#endif
    for (int gridY = 0; gridY < compositeGridHeight; gridY++)
    {
        for (int gridX = 0; gridX < compositeGridWidth; gridX++)
        {
            auto vertexIndex = gridX + gridY * compositeGridWidth;
            float x = vertices[vertexIndex].X() * 0.5f + 0.5f;
            float y = vertices[vertexIndex].Y() * 0.5f + 0.5f;

            std::array<float, 3> color{{1.0f, 1.0f, 1.0f}};
            for (int col = 0; col < 3; col++)
            {
                color[col] = shade[0][col] * (x) * (y) +
                             shade[1][col] * (1 - x) * (y) +
                             shade[2][col] * (x) * (1 - y) +
                             shade[3][col] * (1 - x) * (1 - y);
            }

            colors[vertexIndex] = {color[0],
                                   color[1],
                                   color[2],
                                   1.0f};
        }
    }

    // Only update color buffer.
    m_compositeMesh.Colors().Update();
}

} // namespace MilkdropPreset
} // namespace libprojectM
