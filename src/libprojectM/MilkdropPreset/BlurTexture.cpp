#include "BlurTexture.hpp"

#include <PerfTimers.hpp>

#include "PerFrameContext.hpp"
#include "PresetState.hpp"

#include "MilkdropStaticShaders.hpp"

#include <EngineContext.hpp>

#include <Renderer/Device/RenderDevice.hpp>
#include <Renderer/Point.hpp>
#include <Renderer/ShaderCache.hpp>
#include <Renderer/UniformBlocks.hpp>

#include <array>
#include <cstdlib>

namespace libprojectM {
namespace MilkdropPreset {

BlurTexture::BlurTexture()
    : m_blurMesh(Renderer::VertexBufferUsage::StaticDraw, false, true)
    , m_blurSampler(std::make_shared<Renderer::Sampler>(Renderer::Device::WrapMode::ClampToEdge, Renderer::Device::FilterMode::Linear))
{
    // Scratch color attachment for the legacy copy path. Zero-sized here, so it costs no
    // VRAM unless EnsureRenderTarget() actually falls back to it.
#ifdef PROJECTM_HDR_RENDERING
    m_blurFramebuffer.CreateColorAttachment(0, 0, Renderer::Device::TextureFormat::RGBA16F);
#else
    m_blurFramebuffer.CreateColorAttachment(0, 0);
#endif

    // Initialize blur mesh with a single fullscreen quad.
    m_blurMesh.SetRenderPrimitiveType(Renderer::Mesh::PrimitiveType::TriangleStrip);

    m_blurMesh.Vertices().Set({{-1.0f, -1.0f},
                               {1.0f, -1.0f},
                               {-1.0f, 1.0f},
                               {1.0f, 1.0f}});

    m_blurMesh.UVs().Set({{0.0, 0.0},
                          {1.0, 0.0},
                          {0.0, 1.0},
                          {1.0, 1.0}});

    m_blurMesh.Update();

    // Initialize with empty textures.
    for (size_t i = 0; i < m_blurTextures.size(); i++)
    {
        std::string textureName;
        if (i % 2 == 1)
        {
            textureName = "blur" + std::to_string(i / 2 + 1);
        }

        m_blurTextures[i] = std::make_shared<Renderer::Texture>(textureName, Renderer::Device::TextureHandle{}, Renderer::Device::TextureTarget::Texture2D, 0, 0, false);
    }
}

BlurTexture::~BlurTexture()
{
    m_device->DestroyRenderTarget(m_directFramebufferId);
    m_directFramebufferId = {};
}

void BlurTexture::Initialize(const Renderer::RenderContext& renderContext)
{
    auto staticShaders = libprojectM::MilkdropPreset::MilkdropStaticShaders::Get();

    // Load/compile shader sources
    auto blur1Shader = renderContext.shaderCache->Get("milkdrop_blur1");
    if (!blur1Shader)
    {
        blur1Shader = std::make_shared<Renderer::Shader>();
        blur1Shader->CompileProgram(staticShaders->GetBlurVertexShader(),
                                    staticShaders->GetBlur1FragmentShader());
        renderContext.shaderCache->Insert("milkdrop_blur1", blur1Shader);
    }

    auto blur2Shader = renderContext.shaderCache->Get("milkdrop_blur2");
    if (!blur2Shader)
    {
        blur2Shader = std::make_shared<Renderer::Shader>();
        blur2Shader->CompileProgram(staticShaders->GetBlurVertexShader(),
                                    staticShaders->GetBlur2FragmentShader());
        renderContext.shaderCache->Insert("milkdrop_blur2", blur2Shader);
    }

    m_blur1Shader = blur1Shader;
    m_blur2Shader = blur2Shader;
}

void BlurTexture::SetRequiredBlurLevel(BlurTexture::BlurLevel level)
{
    m_blurLevel = std::max(level, m_blurLevel);
}

void BlurTexture::SetLevelCap(int cap)
{
    m_levelCap = cap;
}

void BlurTexture::SetResolutionScale(float scale)
{
    m_resolutionScale = (scale > 0.0f && scale <= 1.0f) ? scale : 1.0f;
}

auto BlurTexture::EffectiveLevel(BlurTexture::BlurLevel requested) const -> BlurTexture::BlurLevel
{
    if (m_levelCap < 0)
    {
        return requested;
    }
    return std::min(requested, static_cast<BlurLevel>(m_levelCap));
}

auto BlurTexture::GetDescriptorsForBlurLevel(BlurTexture::BlurLevel blurLevel) const -> std::vector<Renderer::TextureSamplerDescriptor>
{
    std::vector<Renderer::TextureSamplerDescriptor> descriptors;
    blurLevel = EffectiveLevel(blurLevel);

    if (blurLevel == BlurLevel::Blur3)
    {
        descriptors.emplace_back(m_blurTextures[1], m_blurSampler, m_blurTextures[1]->Name(), std::string());
        descriptors.emplace_back(m_blurTextures[3], m_blurSampler, m_blurTextures[3]->Name(), std::string());
        descriptors.emplace_back(m_blurTextures[5], m_blurSampler, m_blurTextures[5]->Name(), std::string());
    }
    if (blurLevel == BlurLevel::Blur2)
    {
        descriptors.emplace_back(m_blurTextures[1], m_blurSampler, m_blurTextures[1]->Name(), std::string());
        descriptors.emplace_back(m_blurTextures[3], m_blurSampler, m_blurTextures[3]->Name(), std::string());
    }
    if (blurLevel == BlurLevel::Blur1)
    {
        descriptors.emplace_back(m_blurTextures[1], m_blurSampler, m_blurTextures[1]->Name(), std::string());
    }

    return descriptors;
}

namespace {
auto CopyPathForcedByEnvironment() -> bool;
} // namespace

auto BlurTexture::Prepare(const Renderer::Texture& sourceTexture, const PerFrameContext& perFrameContext) -> bool
{
    m_frame = {};
    if (m_blurLevel == BlurLevel::None)
    {
        return false;
    }

    if (sourceTexture.Width() == 0 ||
        sourceTexture.Height() == 0)
    {
        return false;
    }

    AllocateTextures(sourceTexture);

    if (!EnsureRenderTarget())
    {
        return false;
    }

    m_frame.passes = static_cast<unsigned int>(EffectiveLevel(m_blurLevel)) * 2;
    m_frame.blur1EdgeDarken = static_cast<float>(*perFrameContext.blur1_edge_darken);

    Values blurMin;
    Values blurMax;
    GetSafeBlurMinMaxValues(perFrameContext, blurMin, blurMax);

    auto& scale = m_frame.scale;
    auto& bias = m_frame.bias;

    // figure out the progressive scale & bias needed, at each step,
    // to go from one [min..max] range to the next.
    scale[0] = 1.0f / (blurMax[0] - blurMin[0]);
    bias[0] = -blurMin[0] * scale[0];
    float tempMin = (blurMin[1] - blurMin[0]) / (blurMax[0] - blurMin[0]);
    float tempMax = (blurMax[1] - blurMin[0]) / (blurMax[0] - blurMin[0]);
    scale[1] = 1.0f / (tempMax - tempMin);
    bias[1] = -tempMin * scale[1];
    tempMin = (blurMin[2] - blurMin[1]) / (blurMax[1] - blurMin[1]);
    tempMax = (blurMax[2] - blurMin[1]) / (blurMax[1] - blurMin[1]);
    scale[2] = 1.0f / (tempMax - tempMin);
    bias[2] = -tempMin * scale[2];

    m_frame.source = &sourceTexture;
    return m_frame.passes > 0;
}

void BlurTexture::BeginPasses(bool copyPath)
{
    if (m_frame.source == nullptr)
    {
        return;
    }
    // Remember previously bound framebuffer
    using Renderer::Device::TargetBinding;
    auto& commands = m_device->Commands();
    m_frame.origReadFramebuffer = commands.BoundRenderTarget(TargetBinding::Read);
    m_frame.origDrawFramebuffer = commands.BoundRenderTarget(TargetBinding::Draw);

    if (copyPath)
    {
        m_blurFramebuffer.Bind(0);
    }
}

void BlurTexture::RenderLevel(unsigned int pass, bool copyPath)
{
    if (m_frame.aborted || m_frame.source == nullptr)
    {
        return;
    }
    using Renderer::Device::TargetBinding;
    auto& commands = m_device->Commands();
    const std::array<float, 8> weights = {4.0f, 3.8f, 3.5f, 2.9f, 1.9f, 1.2f, 0.7f, 0.3f}; //<- user can specify these

    // Blending stays on with (one, zero), as it always has; the result is a plain write.
    const auto blend = Renderer::Device::BlendState::Factors(Renderer::Device::BlendFactor::One, Renderer::Device::BlendFactor::Zero);

    if (m_blurTextures[pass]->Empty())
    {
        return;
    }

    // set pixel shader
    std::shared_ptr<Renderer::Shader> blurShader;
    if ((pass % 2) == 0)
    {
        blurShader = m_blur1Shader.lock();
    }
    else
    {
        blurShader = m_blur2Shader.lock();
    }
    if (!blurShader)
    {
        m_frame.aborted = true;
        return;
    }

    Renderer::Device::SetPipeline(*m_device, m_blurMesh.Pipeline(*blurShader, blend));
    blurShader->SetUniformInt("texture_sampler", 0);

    // Point the framebuffer at this pass' destination texture (direct path) or at the
    // shared scratch attachment (copy fallback), and size the viewport to match.
    BindPassTarget(pass, copyPath);

    // The pass's _pm_blur block: both programs declare all of it and read their own constants.
    Renderer::BlurUniforms constants;

    // hook up correct source texture - assume there is only one, at stage 0
    if (pass == 0)
    {
        m_frame.source->Bind(0);
        constants.flipVertical = 1;
    }
    else
    {
        m_blurTextures[pass - 1]->Bind(0);
        constants.flipVertical = 0;
    }
    m_blurSampler->Bind(0);

    float srcWidth = static_cast<float>((pass == 0) ? m_frame.source->Width() : m_blurTextures[pass - 1]->Width());
    float srcHeight = static_cast<float>((pass == 0) ? m_frame.source->Height() : m_blurTextures[pass - 1]->Height());

    float scaleNow = m_frame.scale[pass / 2];
    float biasNow = m_frame.bias[pass / 2];

    // set constants
    if (pass % 2 == 0)
    {
        // pass 1 (long horizontal pass)
        //-------------------------------------
        const float w1 = weights[0] + weights[1];
        const float w2 = weights[2] + weights[3];
        const float w3 = weights[4] + weights[5];
        const float w4 = weights[6] + weights[7];
        const float d1 = 0 + 2 * weights[1] / w1;
        const float d2 = 2 + 2 * weights[3] / w2;
        const float d3 = 4 + 2 * weights[5] / w3;
        const float d4 = 6 + 2 * weights[7] / w4;
        const float w_div = 0.5f / (w1 + w2 + w3 + w4);
        //-------------------------------------
        //float4 _c0; // source texsize (.xy), and inverse (.zw)
        //float4 _c1; // w1..w4
        //float4 _c2; // d1..d4
        //float4 _c3; // scale, bias, w_div, 0
        //-------------------------------------
        constants.c0 = {srcWidth, srcHeight, 1.0f / srcWidth, 1.0f / srcHeight};
        constants.c1 = {w1, w2, w3, w4};
        constants.c2 = {d1, d2, d3, d4};
        constants.c3 = {scaleNow, biasNow, w_div, 0.0};
    }
    else
    {
        // pass 2 (short vertical pass)
        //-------------------------------------
        const float w1 = weights[0] + weights[1] + weights[2] + weights[3];
        const float w2 = weights[4] + weights[5] + weights[6] + weights[7];
        const float d1 = 0 + 2 * ((weights[2] + weights[3]) / w1);
        const float d2 = 2 + 2 * ((weights[6] + weights[7]) / w2);
        const float w_div = 1.0f / ((w1 + w2) * 2);
        //-------------------------------------
        //float4 _c0; // source texsize (.xy), and inverse (.zw)
        //float4 _c5; // w1,w2,d1,d2
        //float4 _c6; // w_div, edge_darken_c1, edge_darken_c2, edge_darken_c3
        //-------------------------------------
        constants.c0 = {srcWidth, srcHeight, 1.0f / srcWidth, 1.0f / srcHeight};
        constants.c5 = {w1, w2, d1, d2};
        // note: only do this first time; if you do it many times,
        // then the super-blurred levels will have big black lines along the top & left sides.
        if (pass == 1)
        {
            // Darken edges
            constants.c6 = {w_div, (1 - m_frame.blur1EdgeDarken), m_frame.blur1EdgeDarken, 5.0f};
        }
        else
        {
            // Don't darken
            constants.c6 = {w_div, 1.0f, 0.0f, 5.0f};
        }
    }
    m_uniforms.Write(constants);

    // Draw fullscreen quad. BindPassTarget() bound the target and set the viewport.
    Renderer::Device::RenderPassDesc blurPass;
    blurPass.target = copyPath ? m_blurFramebuffer.Target(0) : m_directFramebufferId;
    blurPass.binding = TargetBinding::ReadDraw;
    blurPass.label = "blur";
    commands.BeginRenderPass(blurPass);
    m_blurMesh.Draw();
    commands.EndRenderPass();

    if (copyPath)
    {
        // Legacy fallback: the pass rendered into the scratch attachment, so the result
        // still has to be copied into the blur texture.
        m_blurTextures[pass]->Bind(0);
        commands.CopyToBoundTexture(0, m_blurTextures[pass]->Width(), m_blurTextures[pass]->Height());
        m_blurTextures[pass]->Unbind(0);
    }
}

void BlurTexture::EndPasses()
{
    if (m_frame.aborted || m_frame.source == nullptr)
    {
        return;
    }
    using Renderer::Device::TargetBinding;
    auto& commands = m_device->Commands();
    Renderer::Mesh::Unbind();

    // Bind previous framebuffer and reset viewport size
    commands.BindRenderTarget(TargetBinding::Read, m_frame.origReadFramebuffer);
    commands.BindRenderTarget(TargetBinding::Draw, m_frame.origDrawFramebuffer);
    commands.SetViewport({0, 0, m_frame.source->Width(), m_frame.source->Height()});

    Renderer::Shader::Unbind();
}

void BlurTexture::Update(const Renderer::Texture& sourceTexture, const PerFrameContext& perFrameContext)
{
    if (!Prepare(sourceTexture, perFrameContext))
    {
        return;
    }
    const bool copyPath = m_renderPath == RenderPath::Copy;
    BeginPasses(copyPath);
    for (unsigned int pass = 0; pass < m_frame.passes; pass++)
    {
        RenderLevel(pass, copyPath);
    }
    EndPasses();
}

void BlurTexture::AddPasses(Renderer::RenderGraph& graph, const Renderer::Texture& sourceTexture, const PerFrameContext& perFrameContext,
                            Renderer::RenderGraph::Resource source, Renderer::RenderGraph::Resource blurTextures)
{
    using Renderer::RenderGraph;
    m_frame = {};

    // Allocating (or reallocating) the blur textures happens where the blur runs, after the warp
    // pass has sampled last frame's levels. Declared without blur too: the frame's blur stage
    // (perf timers, GPU stage markers) is there either way, as it always was.
    m_prepareSource = &sourceTexture;
    m_prepareContext = &perFrameContext;
    m_steps.at(0) = {this, Step::Prepare, 0, false};
    graph.AddPass("blur prepare", {.kind = RenderGraph::PassKind::Encoder}, m_steps.at(0));
    if (m_blurLevel == BlurLevel::None)
    {
        return;
    }

    // The two render paths are two declarations of the blur: render straight into each level, or
    // render into the scratch target and copy (PROJECTM_BLUR_COPY_PATH, ?blurPath=copy). Before the
    // first frame has probed the format, the path the probe defaults to is declared.
    const bool copyPath = m_renderPath == RenderPath::Copy || (m_renderPath == RenderPath::Undecided && CopyPathForcedByEnvironment());
    const auto passes = static_cast<unsigned int>(EffectiveLevel(m_blurLevel)) * 2;
    // Pass names are string literals picked by a switch rather than a static table: a table of
    // pointers is writable data (relocated at load) and scripts/check_engine_globals.sh lists it.
    const auto levelName = [copyPath](unsigned int pass) -> const char* {
        switch (pass)
        {
            case 0:
                return copyPath ? "blur1 horizontal + copy" : "blur1 horizontal";
            case 1:
                return copyPath ? "blur1 vertical + copy" : "blur1 vertical";
            case 2:
                return copyPath ? "blur2 horizontal + copy" : "blur2 horizontal";
            case 3:
                return copyPath ? "blur2 vertical + copy" : "blur2 vertical";
            case 4:
                return copyPath ? "blur3 horizontal + copy" : "blur3 horizontal";
            default:
                return copyPath ? "blur3 vertical + copy" : "blur3 vertical";
        }
    };

    m_steps.at(1) = {this, Step::Begin, 0, copyPath};
    graph.AddPass(copyPath ? "blur begin (copy path)" : "blur begin", {.kind = RenderGraph::PassKind::Encoder}, m_steps.at(1));
    for (unsigned int pass = 0; pass < passes && pass < NumBlurTextures; pass++)
    {
        m_steps.at(pass + 2) = {this, Step::Level, pass, copyPath};
        // Each level runs its own render pass (and, on the copy path, its copy): the direct path
        // re-attaches the one render target to each level's texture in between.
        graph.AddPass(levelName(pass),
                      {.kind = RenderGraph::PassKind::Encoder, .reads = {pass == 0 ? source : blurTextures}, .writes = {blurTextures}},
                      m_steps.at(pass + 2));
    }
    m_steps.back() = {this, Step::End, 0, copyPath};
    graph.AddPass("blur end", {.kind = RenderGraph::PassKind::Encoder}, m_steps.back());
}

void BlurTexture::Step::operator()(Renderer::RenderGraph::PassContext& /*context*/) const
{
    PROJECTM_PERF_SCOPE(Blur);
    PROJECTM_PERF_GPU_STAGE(Blur);
    // A path declared before the probe decided it (first frame only) follows the probe.
    const bool copy = blur->m_renderPath == RenderPath::Undecided ? copyPath : blur->m_renderPath == RenderPath::Copy;
    switch (kind)
    {
        case Prepare:
            blur->Prepare(*blur->m_prepareSource, *blur->m_prepareContext);
            break;
        case Begin:
            blur->BeginPasses(copy);
            break;
        case Level:
            if (pass < blur->m_frame.passes)
            {
                blur->RenderLevel(pass, copy);
            }
            break;
        case End:
            blur->EndPasses();
            break;
    }
}

namespace {

/**
 * @brief Returns true if the engine asked for the legacy copy path.
 *
 * Ablation switch for benchmarking: the engine's BlurCopyPath render-path flag
 * (PROJECTM_BLUR_COPY_PATH=1, projectm_set_render_path_flags()) restores the
 * render-to-scratch + texture copy behaviour, so the direct path can be A/B'd
 * against it on a single build. See docs/GRAPHICS_PERF_RECOVERY_PLAN.md.
 */
auto CopyPathForcedByEnvironment() -> bool
{
    return EngineContext::Current().HasRenderPath(EngineContext::BlurCopyPath);
}

} // namespace

auto BlurTexture::EnsureRenderTarget() -> bool
{
    if (!m_blurTextures[0] || m_blurTextures[0]->Empty())
    {
        return false;
    }

    if (m_renderPath == RenderPath::Undecided && CopyPathForcedByEnvironment())
    {
        m_renderPath = RenderPath::Copy;
    }

    if (m_renderPath == RenderPath::Undecided)
    {
        using Renderer::Device::TargetBinding;
        auto& commands = m_device->Commands();
        const auto origReadFramebuffer = commands.BoundRenderTarget(TargetBinding::Read);
        const auto origDrawFramebuffer = commands.BoundRenderTarget(TargetBinding::Draw);

        m_directFramebufferId = m_device->CreateRenderTarget();
        commands.BindRenderTarget(TargetBinding::ReadDraw, m_directFramebufferId);
        commands.AttachTexture(TargetBinding::ReadDraw, Renderer::Device::AttachmentPoint::Color0, m_blurTextures[0]->Handle());

        // Probe once: if the blur texture format isn't color-renderable on this driver,
        // keep the old render-to-scratch-then-copy behaviour instead of losing the blur.
        const bool complete = commands.CheckRenderTarget(TargetBinding::ReadDraw).complete;

        commands.BindRenderTarget(TargetBinding::Read, origReadFramebuffer);
        commands.BindRenderTarget(TargetBinding::Draw, origDrawFramebuffer);

        if (complete)
        {
            m_renderPath = RenderPath::Direct;
        }
        else
        {
            m_renderPath = RenderPath::Copy;
            m_device->DestroyRenderTarget(m_directFramebufferId);
            m_directFramebufferId = {};
        }
    }

    if (m_renderPath == RenderPath::Copy)
    {
        // The scratch attachment must be at least as large as the first (largest) blur texture.
        m_blurFramebuffer.SetSize(m_blurTextures[0]->Width(), m_blurTextures[0]->Height());
    }

    return true;
}

void BlurTexture::BindPassTarget(size_t pass, bool copyPath)
{
    const auto& texture = m_blurTextures[pass];
    auto& commands = m_device->Commands();

    if (!copyPath)
    {
        using Renderer::Device::TargetBinding;
        commands.BindRenderTarget(TargetBinding::ReadDraw, m_directFramebufferId);
        commands.AttachTexture(TargetBinding::ReadDraw, Renderer::Device::AttachmentPoint::Color0, texture->Handle());
    }

    commands.SetViewport({0, 0, texture->Width(), texture->Height()});
}

void BlurTexture::AddBindings(int& unit, Renderer::Device::BindGroupDesc& group) const
{
    for (size_t i = 0; i < static_cast<size_t>(EffectiveLevel(m_blurLevel)) * 2; i++)
    {
        if (i % 2 == 1)
        {
            group.AddTexture({unit, m_blurTextures[i]->Type(), m_blurTextures[i]->Handle(),
                              m_blurSampler ? m_blurSampler->Handle() : Renderer::Device::SamplerHandle{}});
            unit++;
        }
    }
}

void BlurTexture::SetUniforms(int& unit, const Renderer::Shader& shader) const
{
    for (size_t i = 0; i < static_cast<size_t>(EffectiveLevel(m_blurLevel)) * 2; i++)
    {
        if (i % 2 == 1)
        {
            shader.SetUniformInt(std::string("sampler_blur" + std::to_string(i / 2 + 1)).c_str(), unit);
            unit++;
        }
    }
}

void BlurTexture::Bind(int& unit, Renderer::Shader& shader) const
{
    for (size_t i = 0; i < static_cast<size_t>(EffectiveLevel(m_blurLevel)) * 2; i++)
    {
        if (i % 2 == 1)
        {
            m_blurTextures[i]->Bind(unit, m_blurSampler);
            shader.SetUniformInt(std::string("sampler_blur" + std::to_string(i / 2 + 1)).c_str(), unit);
            unit++;
        }
    }
}

void BlurTexture::GetSafeBlurMinMaxValues(const PerFrameContext& perFrameContext,
                                          Values& blurMin,
                                          Values& blurMax)
{
    blurMin[0] = static_cast<float>(*perFrameContext.blur1_min);
    blurMin[1] = static_cast<float>(*perFrameContext.blur2_min);
    blurMin[2] = static_cast<float>(*perFrameContext.blur3_min);
    blurMax[0] = static_cast<float>(*perFrameContext.blur1_max);
    blurMax[1] = static_cast<float>(*perFrameContext.blur2_max);
    blurMax[2] = static_cast<float>(*perFrameContext.blur3_max);

    // check that precision isn't wasted in later blur passes [...min-max gap can't grow!]
    // also, if min-max are close to each other, push them apart:
    const float fMinDist = 0.1f;
    if (blurMax[0] - blurMin[0] < fMinDist)
    {
        float avg = (blurMin[0] + blurMax[0]) * 0.5f;
        blurMin[0] = avg - fMinDist * 0.5f;
        blurMax[0] = avg - fMinDist * 0.5f;
    }
    blurMax[1] = std::min(blurMax[0], blurMax[1]);
    blurMin[1] = std::max(blurMin[0], blurMin[1]);
    if (blurMax[1] - blurMin[1] < fMinDist)
    {
        float avg = (blurMin[1] + blurMax[1]) * 0.5f;
        blurMin[1] = avg - fMinDist * 0.5f;
        blurMax[1] = avg - fMinDist * 0.5f;
    }
    blurMax[2] = std::min(blurMax[1], blurMax[2]);
    blurMin[2] = std::max(blurMin[1], blurMin[2]);
    if (blurMax[2] - blurMin[2] < fMinDist)
    {
        float avg = (blurMin[2] + blurMax[2]) * 0.5f;
        blurMin[2] = avg - fMinDist * 0.5f;
        blurMax[2] = avg - fMinDist * 0.5f;
    }
}

void BlurTexture::AllocateTextures(const Renderer::Texture& sourceTexture)
{
    int width = sourceTexture.Width();
    int height = sourceTexture.Height();

    if (m_blurTextures[0] != nullptr &&
        width > 0 &&
        height > 0 &&
        width == m_sourceTextureWidth &&
        height == m_sourceTextureHeight &&
        m_resolutionScale == m_appliedResolutionScale)
    {
        // Size and governor resolution scale unchanged, return.
        return;
    }

    m_appliedResolutionScale = m_resolutionScale;

    // Extra governor downscale (see SetResolutionScale()), applied before the per-level
    // progressive halving below so it compounds across the whole blur chain uniformly.
    width = std::max(16, static_cast<int>(static_cast<float>(width) * m_resolutionScale));
    height = std::max(16, static_cast<int>(static_cast<float>(height) * m_resolutionScale));

    for (size_t i = 0; i < m_blurTextures.size(); i++)
    {
        // main VS = 1024
        // blur0 = 512
        // blur1 = 256  <-  user sees this as "blur1"
        // blur2 = 128
        // blur3 = 128  <-  user sees this as "blur2"
        // blur4 =  64
        // blur5 =  64  <-  user sees this as "blur3"
        if (!(i & 1) || (i < 2))
        {
            width = std::max(16, width / 2);
            height = std::max(16, height / 2);
        }
        int width2 = ((width + 3) / 16) * 16;
        int height2 = ((height + 3) / 4) * 4;

        std::string textureName;
        if (i % 2 == 1)
        {
            textureName = "blur" + std::to_string(i / 2 + 1);
        }

        // This will automatically replace any old texture.
        // The formats are explicitly sized: the blur textures are used as color attachments,
        // and unsized internal formats are not guaranteed to be color-renderable.
#ifdef PROJECTM_HDR_RENDERING
        m_blurTextures[i] = std::make_shared<Renderer::Texture>(textureName, Renderer::Device::TextureTarget::Texture2D, width2, height2, 0, Renderer::Device::TextureFormat::RGBA16F, false);
#else
        m_blurTextures[i] = std::make_shared<Renderer::Texture>(textureName, Renderer::Device::TextureTarget::Texture2D, width2, height2, 0, Renderer::Device::TextureFormat::RGB8, false);
#endif
    }

    m_sourceTextureWidth = sourceTexture.Width();
    m_sourceTextureHeight = sourceTexture.Height();
}

} // namespace MilkdropPreset
} // namespace libprojectM
