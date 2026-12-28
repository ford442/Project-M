#include "PerPixelMesh.hpp"

#include "MilkdropShader.hpp"
#include "MilkdropStaticShaders.hpp"
#include "PerFrameContext.hpp"
#include "PerPixelContext.hpp"
#include "PerPixelGlslLowering.hpp"
#include "PresetState.hpp"

#include <Logging.hpp>
#include <OpenMpConfig.hpp>
#include <Renderer/Device/RenderDevice.hpp>
#include <Renderer/FeedbackFormat.hpp>
#include <Renderer/ShaderCache.hpp>
#include <Renderer/UniformBlocks.hpp>
#include <Utils.hpp>

#include <algorithm>
#include <array>
#include <cassert>
#include <cinttypes>
#include <cmath>
#include <cstddef>
#include <cstdio>

#ifdef PRJM_ENABLE_OPENMP
#include <omp.h>
#endif

namespace libprojectM {
namespace MilkdropPreset {

PerPixelMesh::PerPixelMesh()
    : m_warpMesh(Renderer::VertexBufferUsage::StreamDraw)
{
    m_warpMesh.SetRenderPrimitiveType(Renderer::Mesh::PrimitiveType::Triangles);

    // The per-vertex values the CPU path uploads, at attribute locations 3-7 (WarpPipeline()).
    m_warpMesh.SetVertexBuffer(3, m_radiusAngleBuffer.Handle());
    m_warpMesh.SetVertexBuffer(4, m_zoomRotWarpBuffer.Handle());
    m_warpMesh.SetVertexBuffer(5, m_centerBuffer.Handle());
    m_warpMesh.SetVertexBuffer(6, m_distanceBuffer.Handle());
    m_warpMesh.SetVertexBuffer(7, m_stretchBuffer.Handle());
}

void PerPixelMesh::LoadWarpShader(const PresetState& presetState)
{
    auto source = SelectWarpShaderSource(presetState.warpShaderVersion, presetState.warpShader, presetState.ShaderOptions());
    if (!source)
    {
        LoadWarpShader(std::nullopt);
        return;
    }
    PreparedMilkdropShader shader;
    shader.source = std::move(*source);
    LoadWarpShader(std::move(shader));
}

void PerPixelMesh::LoadWarpShader(std::optional<PreparedMilkdropShader> prepared)
{
    if (!prepared)
    {
        m_warpShader.reset();
        return;
    }
    m_warpShader = std::make_unique<MilkdropShader>(MilkdropShader::ShaderType::WarpShader);
    m_warpShader->LoadPrepared(std::move(*prepared));
}

auto PerPixelMesh::SelectWarpShaderSource(int warpShaderVersion, const std::string& warpShader,
                                          const ShaderTranspiler::ShaderOptions& options) -> std::optional<MilkdropShaderSource>
{
    // Compile warp shader if preset specifies one.
    if (warpShaderVersion <= 0 || warpShader.empty())
    {
        return std::nullopt;
    }

    try
    {
        auto source = MilkdropShader::AnalyzeCode(MilkdropShader::ShaderType::WarpShader, warpShader, options);
        LOG_DEBUG("[PerPixelMesh] Successfully loaded preset warp shader code.");
        return source;
    }
    catch (Renderer::ShaderException& ex)
    {
        LOG_ERROR("[PerPixelMesh] Error loading warp shader code:" + ex.message());
        LOG_DEBUG("[PerPixelMesh] Warp shader code:\n" + warpShader);
        return std::nullopt;
    }
}

void PerPixelMesh::LoadWarpPasses(const PresetState& presetState)
{
    m_warpPasses.Clear();
    if (!m_warpShader || presetState.warpPassShaders.empty())
    {
        return;
    }
    if (!m_warpShader->ReferencesLastPass())
    {
        // Their output would go unused.
        LOG_WARN("[PerPixelMesh] warp_nPasses is set, but the warp shader never samples sampler_lastpass; skipping the extra passes.");
        return;
    }

    try
    {
        m_warpPasses.Load(presetState.warpPassShaders, presetState.ShaderOptions());
    }
    catch (Renderer::ShaderException& ex)
    {
        LOG_ERROR("[PerPixelMesh] Error loading warp pass shader code: " + ex.message());
        m_warpPasses.Clear();
        m_warpShader.reset();
    }
}

auto PerPixelMesh::WarpPassCount() const -> int
{
    return m_warpPasses.Count();
}

void PerPixelMesh::CompileWarpShader(PresetState& presetState)
{
    if (m_warpShader)
    {
        try
        {
            // The warp shader first: it resolves the random texture slots it shares with its
            // passes and the composite shader, as background preparation predicted.
            m_warpShader->LoadTexturesAndCompile(presetState);
            m_warpPasses.Compile(presetState);
            m_warpShader->SetPassIndex(m_warpPasses.Count());
            LOG_DEBUG("[PerPixelMesh] Successfully compiled warp shader code.");
        }
        catch (Renderer::ShaderException& ex)
        {
            LOG_ERROR("[PerPixelMesh] Error compiling warp shader code: " + ex.message());
            m_warpPasses.Clear();
            m_warpShader.reset();
        }
    }
}

auto PerPixelMesh::IsWarpShaderCompilePending() const -> bool
{
    return m_warpShader && (m_warpShader->IsCompilePending() || m_warpPasses.IsCompilePending());
}

auto PerPixelMesh::IsWarpShaderCompileComplete() const -> bool
{
    return !m_warpShader || (m_warpShader->IsCompileComplete() && m_warpPasses.IsCompileComplete());
}

void PerPixelMesh::FinishWarpShader(PresetState& presetState)
{
    if (!IsWarpShaderCompilePending())
    {
        return;
    }

    try
    {
        m_warpShader->FinishCompile(presetState);
        m_warpPasses.FinishCompile(presetState);
        LOG_DEBUG("[PerPixelMesh] Successfully compiled warp shader code.");
    }
    catch (Renderer::ShaderException& ex)
    {
        LOG_ERROR("[PerPixelMesh] Error compiling warp shader code: " + ex.message());
        m_warpPasses.Clear();
        m_warpShader.reset();
    }
}

void PerPixelMesh::Draw(const PresetState& presetState,
                        const PerFrameContext& perFrameContext,
                        PerPixelContext& perPixelContext,
                        const std::vector<std::unique_ptr<PerPixelContext>>& perPixelContextPool)
{
    if (presetState.renderContext.viewportSizeX == 0 ||
        presetState.renderContext.viewportSizeY == 0 ||
        presetState.renderContext.perPixelMeshX == 0 ||
        presetState.renderContext.perPixelMeshY == 0)
    {
        return;
    }

    // Initialize or recreate the mesh (if grid size changed)
    InitializeMesh(presetState);

    // Calculate the dynamic movement values
    CalculateMesh(presetState, perFrameContext, perPixelContext, perPixelContextPool);

    // Render the resulting mesh.
    WarpedBlit(presetState, perFrameContext);
}

void PerPixelMesh::InitializeMesh(const PresetState& presetState)
{
    if (m_gridSizeX != presetState.renderContext.perPixelMeshX ||
        m_gridSizeY != presetState.renderContext.perPixelMeshY)
    {
        m_gridSizeX = presetState.renderContext.perPixelMeshX;
        m_gridSizeY = presetState.renderContext.perPixelMeshY;

        // Grid size has changed, resize buffers accordingly
        const size_t vertexCount = static_cast<size_t>(m_gridSizeX + 1) * static_cast<size_t>(m_gridSizeY + 1);

        m_warpMesh.SetVertexCount(vertexCount);
        m_radiusAngleBuffer.Resize(vertexCount);
        m_zoomRotWarpBuffer.Resize(vertexCount);
        m_centerBuffer.Resize(vertexCount);
        m_distanceBuffer.Resize(vertexCount);
        m_stretchBuffer.Resize(vertexCount);

        m_warpMesh.Indices().Resize(static_cast<size_t>(m_gridSizeX) * static_cast<size_t>(m_gridSizeY) * 6);
    }
    else if (m_viewportWidth == presetState.renderContext.viewportSizeX &&
             m_viewportHeight == presetState.renderContext.viewportSizeY)
    {
        // Nothing changed, just go on to the dynamic calculation.
        return;
    }

    m_viewportWidth = presetState.renderContext.viewportSizeX;
    m_viewportHeight = presetState.renderContext.viewportSizeY;
    m_staticDataDirty = true;

    const float aspectX = presetState.renderContext.aspectX;
    const float aspectY = presetState.renderContext.aspectY;

    // Either viewport size or mesh size changed, reinitialize the vertices.
    auto& vertices = m_warpMesh.Vertices();
#ifdef PRJM_ENABLE_OPENMP
#pragma omp parallel for collapse(2) schedule(static) if (((m_gridSizeX + 1) * (m_gridSizeY + 1)) >= libprojectM::OpenMp::kMinPerPixelMeshVerts)
#endif
    for (int gridY = 0; gridY <= m_gridSizeY; gridY++)
    {
        for (int gridX = 0; gridX <= m_gridSizeX; gridX++)
        {
            const int vertexIndex = gridY * (m_gridSizeX + 1) + gridX;
            const float x = static_cast<float>(gridX) / static_cast<float>(m_gridSizeX) * 2.0f - 1.0f;
            const float y = static_cast<float>(gridY) / static_cast<float>(m_gridSizeY) * 2.0f - 1.0f;
            vertices[vertexIndex] = {x, y};

            // Milkdrop uses sqrtf, but hypotf is probably safer.
            m_radiusAngleBuffer[vertexIndex].radius = hypotf(x * aspectX, y * aspectY);
            if (gridY == m_gridSizeY / 2 && gridX == m_gridSizeX / 2)
            {
                m_radiusAngleBuffer[vertexIndex].angle = 0.0f;
            }
            else
            {
                m_radiusAngleBuffer[vertexIndex].angle = atan2f(y * aspectY, x * aspectX);
            }
        }
    }

    // Generate triangle lists for drawing the main warp mesh.
    // Flatten (quadrant, slice, gridX) -> cellIndex so each thread writes a
    // disjoint 6-index slice of m_warpMesh.Indices().
    const int halfGridX = m_gridSizeX / 2;
    const int halfGridY = m_gridSizeY / 2;
    const int cellsPerQuadrant = halfGridX * halfGridY;
    const int totalCells = 4 * cellsPerQuadrant;

#ifdef PRJM_ENABLE_OPENMP
#pragma omp parallel for schedule(static) if (totalCells >= libprojectM::OpenMp::kMinPerPixelMeshVerts)
#endif
    for (int cellIndex = 0; cellIndex < totalCells; cellIndex++)
    {
        const int quadrant = cellIndex / cellsPerQuadrant;
        const int local = cellIndex % cellsPerQuadrant;
        const int slice = local / halfGridX;
        const int gridX = local % halfGridX;
        const int vertexListIndex = cellIndex * 6;

        int xReference = gridX;
        int yReference = slice;

        if ((quadrant & 1) != 0)
        {
            xReference = m_gridSizeX - 1 - xReference;
        }
        if ((quadrant & 2) != 0)
        {
            yReference = m_gridSizeY - 1 - yReference;
        }

        int const vertex = xReference + yReference * (m_gridSizeX + 1);

        // 0 - 1      3
        //   /      /
        // 2      4 - 5
        auto& indices = m_warpMesh.Indices();
        indices[vertexListIndex + 0] = vertex;
        indices[vertexListIndex + 1] = vertex + 1;
        indices[vertexListIndex + 2] = vertex + m_gridSizeX + 1;
        indices[vertexListIndex + 3] = vertex + 1;
        indices[vertexListIndex + 4] = vertex + m_gridSizeX + 1;
        indices[vertexListIndex + 5] = vertex + m_gridSizeX + 2;
    }
}

void PerPixelMesh::CalculateMesh(const PresetState& presetState, const PerFrameContext& perFrameContext,
                                 PerPixelContext& perPixelContext,
                                 const std::vector<std::unique_ptr<PerPixelContext>>& perPixelContextPool)
{
    // Cache some per-frame values as floats
    float zoom = static_cast<float>(*perFrameContext.zoom);
    float zoomExp = static_cast<float>(*perFrameContext.zoomexp);
    float rot = static_cast<float>(*perFrameContext.rot);
    float warp = static_cast<float>(*perFrameContext.warp);
    float cx = static_cast<float>(*perFrameContext.cx);
    float cy = static_cast<float>(*perFrameContext.cy);
    float dx = static_cast<float>(*perFrameContext.dx);
    float dy = static_cast<float>(*perFrameContext.dy);
    float sx = static_cast<float>(*perFrameContext.sx);
    float sy = static_cast<float>(*perFrameContext.sy);

    auto& vertices = m_warpMesh.Vertices();

    if (UsesGpuPerPixel(presetState))
    {
        // The equations were compiled into the warp vertex shader, so the ten transform
        // channels are produced per vertex on the GPU; WarpedBlit() passes the per-frame
        // seeds as uniforms. What is left here is the part that has to run in vertex order
        // on the CPU, if the preset has one, and the static grid after a resize.
        if (presetState.perPixelGpuCpuSlice)
        {
            RunCpuSlice(*presetState.perPixelGpuCpuSlice, presetState, perFrameContext, perPixelContext);
        }
        UploadStaticData();
        return;
    }

    // When no per-pixel code is active, we can safely parallelize the mesh calculation
    if (!perPixelContext.perPixelCodeHandle)
    {
        const int vertexCount = (m_gridSizeX + 1) * (m_gridSizeY + 1);

#ifdef PRJM_ENABLE_OPENMP
        // The pool was sized from omp_get_max_threads() when the preset loaded; the host can
        // raise that later (omp_set_num_threads, OMP_NUM_THREADS). Never run more threads
        // than there are contexts: thread 0 uses perPixelContext, thread N pool[N - 1].
        const int contextCount = static_cast<int>(perPixelContextPool.size()) + 1;
#pragma omp parallel for schedule(static) num_threads(contextCount) if (vertexCount >= libprojectM::OpenMp::kMinPerPixelMeshVerts)
#endif
        for (int vertex = 0; vertex < vertexCount; vertex++)
        {
            auto& curZoomRotWarp = m_zoomRotWarpBuffer[vertex];
            auto& curCenter = m_centerBuffer[vertex];
            auto& curDistance = m_distanceBuffer[vertex];
            auto& curStretch = m_stretchBuffer[vertex];

            curZoomRotWarp.zoom = zoom;
            curZoomRotWarp.zoomExp = zoomExp;
            curZoomRotWarp.rot = rot;
            curZoomRotWarp.warp = warp;
            curCenter = {cx, cy};
            curDistance = {dx, dy};
            curStretch = {sx, sy};
        }
    }
    else
    {
        // Per-pixel code is active. Each vertex reads its own static grid data
        // (vertices[]/m_radiusAngleBuffer[]) and per-frame values and writes its
        // own output slot, and each thread runs on its own eval context. That
        // gives the single-threaded result only when no vertex can see another:
        // the preset emptied the context pool at load for a program that carries
        // variables between vertices or uses memory, regs or rand()
        // (MilkdropPreset::ClassifyPerPixelEvaluationOrder()), and this loop
        // never runs more threads than there are contexts.
        const int vertexCount = (m_gridSizeX + 1) * (m_gridSizeY + 1);

#ifdef PRJM_ENABLE_OPENMP
        // The pool was sized from omp_get_max_threads() when the preset loaded; the host can
        // raise that later (omp_set_num_threads, OMP_NUM_THREADS). Never run more threads
        // than there are contexts: thread 0 uses perPixelContext, thread N pool[N - 1].
        const int contextCount = static_cast<int>(perPixelContextPool.size()) + 1;
#pragma omp parallel for schedule(static) num_threads(contextCount) if (vertexCount >= libprojectM::OpenMp::kMinPerPixelMeshVerts)
#endif
        for (int vertex = 0; vertex < vertexCount; vertex++)
        {
#ifdef PRJM_ENABLE_OPENMP
            const int threadIndex = omp_get_thread_num();
#else
            const int threadIndex = 0;
#endif
            // perPixelContext is not re-entrant, so only thread 0 may use it.
            // Signed: without OpenMP threadIndex is the constant 0, and an unsigned
            // comparison against it is tautological.
            const int poolSize = static_cast<int>(perPixelContextPool.size());
            assert(threadIndex == 0 || threadIndex <= poolSize);
            PerPixelContext* threadContext = &perPixelContext;
            if (threadIndex > 0 && threadIndex <= poolSize)
            {
                threadContext = perPixelContextPool[threadIndex - 1].get();
            }
            PerPixelContext& ctx = *threadContext;

            auto& curVertex = vertices[vertex];
            auto& curRadiusAngle = m_radiusAngleBuffer[vertex];
            auto& curZoomRotWarp = m_zoomRotWarpBuffer[vertex];
            auto& curCenter = m_centerBuffer[vertex];
            auto& curDistance = m_distanceBuffer[vertex];
            auto& curStretch = m_stretchBuffer[vertex];

            // Execute per-vertex/per-pixel code if the preset uses it.
            *ctx.x = static_cast<double>(curVertex.X() * 0.5f * presetState.renderContext.aspectX + 0.5f);
            *ctx.y = static_cast<double>(curVertex.Y() * 0.5f * presetState.renderContext.aspectY + 0.5f);
            *ctx.rad = static_cast<double>(curRadiusAngle.radius);
            *ctx.ang = static_cast<double>(-curRadiusAngle.angle);
            *ctx.zoom = static_cast<double>(*perFrameContext.zoom);
            *ctx.zoomexp = static_cast<double>(*perFrameContext.zoomexp);
            *ctx.rot = static_cast<double>(*perFrameContext.rot);
            *ctx.warp = static_cast<double>(*perFrameContext.warp);
            *ctx.cx = static_cast<double>(*perFrameContext.cx);
            *ctx.cy = static_cast<double>(*perFrameContext.cy);
            *ctx.dx = static_cast<double>(*perFrameContext.dx);
            *ctx.dy = static_cast<double>(*perFrameContext.dy);
            *ctx.sx = static_cast<double>(*perFrameContext.sx);
            *ctx.sy = static_cast<double>(*perFrameContext.sy);

            ctx.ExecutePerPixelCode();

            curZoomRotWarp.zoom = static_cast<float>(*ctx.zoom);
            curZoomRotWarp.zoomExp = static_cast<float>(*ctx.zoomexp);
            curZoomRotWarp.rot = static_cast<float>(*ctx.rot);
            curZoomRotWarp.warp = static_cast<float>(*ctx.warp);
            curCenter = {static_cast<float>(*ctx.cx),
                         static_cast<float>(*ctx.cy)};
            curDistance = {static_cast<float>(*ctx.dx),
                           static_cast<float>(*ctx.dy)};
            curStretch = {static_cast<float>(*ctx.sx),
                          static_cast<float>(*ctx.sy)};
        }
    }

    UploadStaticData();
    m_zoomRotWarpBuffer.Update();
    m_centerBuffer.Update();
    m_distanceBuffer.Update();
    m_stretchBuffer.Update();
}

void PerPixelMesh::RunCpuSlice(const PerPixelGlslLowering::CpuSlice& slice,
                               const PresetState& presetState,
                               const PerFrameContext& perFrameContext,
                               PerPixelContext& perPixelContext)
{
    // One thread, vertex order, on the context the slice was lowered from: that is what
    // makes carried locals and rand() match single-threaded CPU evaluation exactly.
    const auto& vertices = m_warpMesh.Vertices();
    const int vertexCount = (m_gridSizeX + 1) * (m_gridSizeY + 1);
    const int valueCount = slice.ValueCount();
    std::array<float, PerPixelGlslLowering::MaxCpuValues> values{};

    for (int vertex = 0; vertex < vertexCount; vertex++)
    {
        const auto& curVertex = vertices[vertex];
        const auto& curRadiusAngle = m_radiusAngleBuffer[vertex];

        // Seeded exactly as CalculateMesh() seeds the full program.
        *perPixelContext.x = static_cast<double>(curVertex.X() * 0.5f * presetState.renderContext.aspectX + 0.5f);
        *perPixelContext.y = static_cast<double>(curVertex.Y() * 0.5f * presetState.renderContext.aspectY + 0.5f);
        *perPixelContext.rad = static_cast<double>(curRadiusAngle.radius);
        *perPixelContext.ang = static_cast<double>(-curRadiusAngle.angle);
        *perPixelContext.zoom = static_cast<double>(*perFrameContext.zoom);
        *perPixelContext.zoomexp = static_cast<double>(*perFrameContext.zoomexp);
        *perPixelContext.rot = static_cast<double>(*perFrameContext.rot);
        *perPixelContext.warp = static_cast<double>(*perFrameContext.warp);
        *perPixelContext.cx = static_cast<double>(*perFrameContext.cx);
        *perPixelContext.cy = static_cast<double>(*perFrameContext.cy);
        *perPixelContext.dx = static_cast<double>(*perFrameContext.dx);
        *perPixelContext.dy = static_cast<double>(*perFrameContext.dy);
        *perPixelContext.sx = static_cast<double>(*perFrameContext.sx);
        *perPixelContext.sy = static_cast<double>(*perFrameContext.sy);

        slice.Execute(values.data());

        // The values travel in the attributes the CPU path fills with its transform
        // channels; see PerPixelGlslLowering::CpuValueAttributeLocation().
        if (valueCount > 0)
        {
            m_centerBuffer[vertex] = {values[0], values[1]};
        }
        if (valueCount > 2)
        {
            m_distanceBuffer[vertex] = {values[2], values[3]};
        }
        if (valueCount > 4)
        {
            m_stretchBuffer[vertex] = {values[4], values[5]};
        }
        if (valueCount > 6)
        {
            m_zoomRotWarpBuffer[vertex] = {values[6], values[7], values[8], values[9]};
        }
    }

    if (valueCount > 0)
    {
        m_centerBuffer.Update();
    }
    if (valueCount > 2)
    {
        m_distanceBuffer.Update();
    }
    if (valueCount > 4)
    {
        m_stretchBuffer.Update();
    }
    if (valueCount > 6)
    {
        m_zoomRotWarpBuffer.Update();
    }
}

void PerPixelMesh::UploadStaticData()
{
    // The grid positions, radius/angle and indices only change in InitializeMesh(), on a
    // resize or a mesh size change. Uploading them every frame was 100-400 KB of buffer
    // traffic per frame at high mesh quality, for data the GPU already had.
    if (!m_staticDataDirty)
    {
        return;
    }
    m_warpMesh.Update();
    m_radiusAngleBuffer.Update();
    m_staticDataDirty = false;
}

void PerPixelMesh::WarpedBlit(const PresetState& presetState,
                              const PerFrameContext& perFrameContext)
{
    // Warp stuff
    float const warpTime = presetState.renderContext.time * presetState.warpAnimSpeed;
    float const warpScaleInverse = 1.0f / presetState.warpScale;
    glm::vec4 const warpFactors{
        11.68f + 4.0f * cosf(warpTime * 1.413f + 10),
        8.77f + 3.0f * cosf(warpTime * 1.113f + 7),
        10.54f + 3.0f * cosf(warpTime * 1.233f + 3),
        11.49f + 4.0f * cosf(warpTime * 0.933f + 5),
    };

    // Texel alignment
    glm::vec2 const texelOffsets{presetState.renderContext.texelOffsetX / static_cast<float>(presetState.renderContext.viewportSizeX),
                                 presetState.renderContext.texelOffsetY / static_cast<float>(presetState.renderContext.viewportSizeY)};

    // Decay
    float decay = std::min(static_cast<float>(*perFrameContext.decay), 1.0f);

    // The warp vertex shader's block (and the default fragment shader's u_flipMainTex).
    Renderer::WarpUniforms warp;
    warp.vertexTransformation = PresetState::orthogonalProjection;
    warp.aspect = {presetState.renderContext.aspectX,
                   presetState.renderContext.aspectY,
                   presetState.renderContext.invAspectX,
                   presetState.renderContext.invAspectY};
    warp.warpFactors = warpFactors;
    warp.texelOffset = texelOffsets;
    warp.warpTime = warpTime;
    warp.warpScaleInverse = warpScaleInverse;
    warp.decay = decay;

    // No blending between presets here, so blending is off.
    const Renderer::Shader* warpProgram{nullptr};
    if (!m_warpShader)
    {
        auto perPixelMeshShader = GetDefaultWarpShader(presetState);
        warpProgram = perPixelMeshShader.get();
        // The default warp path skips the pre-warp CopyTexture flip, so the
        // main texture is supplied un-flipped.  Signal the fragment shader to
        // fold the V-flip into the sample coordinate instead.
        warp.flipMainTex = 1;
        warp.ditherAmplitude = Renderer::WarpDitherAmplitude(presetState.renderContext.feedbackFormat);
        m_uniforms.Write(warp);
        WritePerPixelUniforms(presetState, perFrameContext);
    }
    else
    {
        const auto writeWarpUniforms = [&](const MilkdropShader& shader) {
            // An extra pass renders upside down: see MilkdropShader::SetExtraPass().
            warp.vertexTransformation = shader.VertexTransformation();
            m_uniforms.Write(warp);
            WritePerPixelUniforms(presetState, perFrameContext);
        };

        // Extra passes (warp_nPasses) draw the same mesh into their own targets first.
        const auto mainTexture = MainTextureBinding(presetState, perFrameContext);
        m_warpShader->SetLastPassTexture(m_warpPasses.Render(presetState, perFrameContext, [&](MilkdropShader& pass) {
            writeWarpUniforms(pass);
            DrawWarpMesh(presetState, perFrameContext, pass.Shader()); }, presetState.warpPassTargets, mainTexture));

        m_warpShader->LoadVariables(presetState, perFrameContext, mainTexture);
        auto& shader = m_warpShader->Shader();
        warpProgram = &shader;
        writeWarpUniforms(*m_warpShader);
    }

    DrawWarpMesh(presetState, perFrameContext, *warpProgram);
}

auto PerPixelMesh::WarpPipeline(const Renderer::Shader& shader) const -> Renderer::Device::PipelineDesc
{
    auto desc = m_warpMesh.Pipeline(shader, Renderer::Device::BlendState::Replace());
    // The per-vertex values the CPU path uploads (attribute locations 3-7, see the constructor).
    Renderer::VertexBuffer<RadiusAngle>::AddToLayout(desc.vertexLayout, 3);
    Renderer::VertexBuffer<ZoomRotWarp>::AddToLayout(desc.vertexLayout, 4);
    Renderer::VertexBuffer<Renderer::Point>::AddToLayout(desc.vertexLayout, 5);
    Renderer::VertexBuffer<Renderer::Point>::AddToLayout(desc.vertexLayout, 6);
    Renderer::VertexBuffer<Renderer::Point>::AddToLayout(desc.vertexLayout, 7);
    return desc;
}

auto PerPixelMesh::MainTextureBinding(const PresetState& presetState, const PerFrameContext& perFrameContext) const -> Renderer::Device::TextureBinding
{
    assert(!presetState.mainTexture.expired());
    // The wrap mode follows the preset's "wrap" variable; linear filtering gets interpolation right.
    const auto& sampler = *perFrameContext.wrap > 0.0001f ? m_perPixelSamplerRepeat : m_perPixelSamplerClamp;
    return presetState.mainTexture.lock()->Binding(0, &sampler);
}

void PerPixelMesh::DrawWarpMesh(const PresetState& presetState, const PerFrameContext& perFrameContext,
                                const Renderer::Shader& program)
{
    // The default warp shader's texture_sampler; a custom warp shader's bind group (LoadVariables())
    // has it on unit 0 already.
    Renderer::Device::BindGroupDesc group;
    group.AddTexture(MainTextureBinding(presetState, perFrameContext));
    Renderer::Device::Commands().SetBindGroup(group, {});

    Renderer::Device::SetPipeline(WarpPipeline(program));
    m_warpMesh.Draw();
}

auto PerPixelMesh::HasCustomWarpShader() const -> bool
{
    return m_warpShader != nullptr;
}

auto PerPixelMesh::UsesGpuPerPixel(const PresetState& presetState) -> bool
{
    return !presetState.perPixelGpuGlsl.empty();
}

auto PerPixelMesh::WarpShaderCacheKey(const PresetState& presetState) -> std::string
{
    if (!UsesGpuPerPixel(presetState))
    {
        return "milkdrop_default_warp_shader";
    }

    // Every preset on the GPU path has its own vertex shader, so the program cache must
    // be keyed by the generated code and not by the name of the default warp shader.
    // std::hash is 32 bits on wasm32, where a collision would silently draw another
    // preset's warp; a 64-bit FNV-1a plus the length makes that a non-event.
    char key[80];
    std::snprintf(key, sizeof(key), "milkdrop_default_warp_shader_gpu_%016" PRIx64 "_%zu",
                  Utils::Fnv1a64(presetState.perPixelGpuGlsl), presetState.perPixelGpuGlsl.size());
    return key;
}

auto PerPixelMesh::GetDefaultWarpShader(const PresetState& presetState) -> std::shared_ptr<Renderer::Shader>
{
    const auto cacheKey = WarpShaderCacheKey(presetState);

    if (m_perPixelMeshShader && cacheKey == m_perPixelMeshShaderKey)
    {
        return m_perPixelMeshShader;
    }

    auto& shaderCache = *presetState.renderContext.shaderCache;
    auto perPixelMeshShader = shaderCache.Get(cacheKey);
    if (!perPixelMeshShader)
    {
        auto staticShaders = libprojectM::MilkdropPreset::MilkdropStaticShaders::Get();

        perPixelMeshShader = std::make_shared<Renderer::Shader>();
        perPixelMeshShader->CompileProgram(
            PerPixelGlslLowering::ComposeWarpVertexShader(presetState.perPixelGpuGlsl),
            staticShaders->GetPresetWarpFragmentShader(),
            Renderer::Device::BindGroupLayoutDesc{}.AddTexture("texture_sampler", 0));

        if (UsesGpuPerPixel(presetState))
        {
            // One program per GPU-path preset: bounded, least recently used goes first.
            shaderCache.InsertEvictable(cacheKey, perPixelMeshShader);
        }
        else
        {
            shaderCache.Insert(cacheKey, perPixelMeshShader);
        }
    }

    // Held strongly: eviction from the cache must not delete a program this preset is
    // still drawing with. It is released when the preset (and this mesh) goes away.
    m_perPixelMeshShader = perPixelMeshShader;
    m_perPixelMeshShaderKey = cacheKey;

    return perPixelMeshShader;
}

auto PerPixelMesh::PerFrameValues(const PresetState& presetState, const PerFrameContext& perFrameContext) -> PerPixelUniforms
{
    PerPixelUniforms block;
    block.seedTransforms = {static_cast<float>(*perFrameContext.zoom),
                            static_cast<float>(*perFrameContext.zoomexp),
                            static_cast<float>(*perFrameContext.rot),
                            static_cast<float>(*perFrameContext.warp)};
    block.seedCenter = {static_cast<float>(*perFrameContext.cx),
                        static_cast<float>(*perFrameContext.cy)};
    block.seedDistance = {static_cast<float>(*perFrameContext.dx),
                          static_cast<float>(*perFrameContext.dy)};
    block.seedStretch = {static_cast<float>(*perFrameContext.sx),
                         static_cast<float>(*perFrameContext.sy)};

    // By UniformFlags bit (PerPixelGlslLowering::ScalarUniformName()). The block holds every
    // value whether or not the generated code reads it.
    auto& scalars = block.scalars;
    scalars[0] = static_cast<float>(*perFrameContext.time);
    scalars[1] = static_cast<float>(*perFrameContext.fps);
    scalars[2] = static_cast<float>(*perFrameContext.frame);
    scalars[3] = static_cast<float>(*perFrameContext.progress);
    scalars[4] = static_cast<float>(*perFrameContext.bass);
    scalars[5] = static_cast<float>(*perFrameContext.mid);
    scalars[6] = static_cast<float>(*perFrameContext.treb);
    scalars[7] = static_cast<float>(*perFrameContext.bass_att);
    scalars[8] = static_cast<float>(*perFrameContext.mid_att);
    scalars[9] = static_cast<float>(*perFrameContext.treb_att);
    scalars[10] = static_cast<float>(presetState.renderContext.perPixelMeshX);
    scalars[11] = static_cast<float>(presetState.renderContext.perPixelMeshY);
    scalars[12] = static_cast<float>(presetState.renderContext.viewportSizeX);
    scalars[13] = static_cast<float>(presetState.renderContext.viewportSizeY);
    scalars[14] = presetState.renderContext.aspectX;
    scalars[15] = presetState.renderContext.aspectY;
    static_assert(PerPixelGlslLowering::UniformAspectY == 1u << 15u, "scalars[] follows the UniformFlags bits");

    // The pm_* musical-time variables, from the per-frame context so a per-frame assignment
    // carries over exactly as it does on the CPU path.
    for (int index = 0; index < RhythmVariables::Count; index++)
    {
        scalars.at(PerPixelGlslLowering::RhythmUniformFirstBit + index) =
            static_cast<float>(perFrameContext.rhythm.Value(static_cast<RhythmVariables::Index>(index)));
    }

    for (int index = 0; index < QVarCount; index++)
    {
        block.q.at(index) = static_cast<float>(*perFrameContext.q_vars[index]);
    }
    return block;
}

void PerPixelMesh::WritePerPixelUniforms(const PresetState& presetState,
                                         const PerFrameContext& perFrameContext)
{
    if (!UsesGpuPerPixel(presetState))
    {
        return;
    }

    m_uniforms.Write(PerFrameValues(presetState, perFrameContext));
}

} // namespace MilkdropPreset
} // namespace libprojectM
