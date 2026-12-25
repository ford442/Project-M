#include "RaymarchPass.hpp"

#include "PresetState.hpp"
#include "Utils.hpp"

#include <Logging.hpp>

#include <Renderer/Device/RenderDevice.hpp>
#include <Renderer/Shader.hpp>

#include <algorithm>
#include <array>
#include <cmath>

namespace libprojectM {
namespace MilkdropPreset {

namespace {

/// Whether shader code can read the main texture: any spelling, macros included. A wrong yes costs a copy.
auto MentionsMainTexture(const std::string& code) -> bool
{
    const auto lowerCase = Utils::ToLower(Utils::StripComments(code));
    constexpr std::array<const char*, 4> names{"_main", "getmain", "getpixel", "lastpass"};
    return std::any_of(names.begin(), names.end(), [&lowerCase](const char* name) { return lowerCase.find(name) != std::string::npos; });
}

} // namespace

RaymarchPass::RaymarchPass()
    : m_quad(Renderer::VertexBufferUsage::StaticDraw, false, true)
{
}

void RaymarchPass::Load(const RaymarchPassDesc& desc, const ShaderTranspiler::ShaderOptions& options)
{
    m_desc = desc;
    m_readsMain = MentionsMainTexture(desc.shader);
    try
    {
        m_shader = std::make_unique<MilkdropShader>(MilkdropShader::ShaderType::RaymarchShader);
        m_shader->LoadCode(desc.shader, options);
    }
    catch (const Renderer::ShaderException& ex)
    {
        Disable(ex.message());
        return;
    }

    m_quad.SetRenderPrimitiveType(Renderer::Mesh::PrimitiveType::TriangleStrip);
    m_quad.SetVertexCount(4);
    m_quad.Vertices().Set({{-1.0f, 1.0f}, {1.0f, 1.0f}, {-1.0f, -1.0f}, {1.0f, -1.0f}});
    m_quad.UVs().Set({{0.0f, 0.0f}, {1.0f, 0.0f}, {0.0f, 1.0f}, {1.0f, 1.0f}});
    m_quad.Indices().Set({0, 1, 2, 3});
    m_quad.Update();
}

void RaymarchPass::Disable(const std::string& reason)
{
    LOG_WARN("[MilkdropPreset] [pm_ext] The raymarch shader does not compile; the preset renders without the pass. " + reason);
    m_shader.reset();
}

auto RaymarchPass::Enabled() const -> bool
{
    return m_shader != nullptr;
}

auto RaymarchPass::Layer() const -> RaymarchPassDesc::Layer
{
    return m_desc.layer;
}

auto RaymarchPass::ReadsMainTexture() const -> bool
{
    return m_readsMain;
}

void RaymarchPass::Compile(PresetState& presetState)
{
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
        Disable(ex.message());
    }
}

auto RaymarchPass::IsCompilePending() const -> bool
{
    return m_shader && m_shader->IsCompilePending();
}

auto RaymarchPass::IsCompileComplete() const -> bool
{
    return !m_shader || m_shader->IsCompileComplete();
}

void RaymarchPass::FinishCompile(PresetState& presetState)
{
    if (!IsCompilePending())
    {
        return;
    }
    try
    {
        m_shader->FinishCompile(presetState);
    }
    catch (const Renderer::ShaderException& ex)
    {
        Disable(ex.message());
    }
}

void RaymarchPass::Render(const PresetState& presetState, const PerFrameContext& perFrameContext)
{
    if (!m_shader)
    {
        return;
    }

    const auto scaled = [scale = std::clamp(presetState.renderContext.raymarchResolutionScale, MinResolutionScale, 1.0f)](int size) {
        return std::max(1, static_cast<int>(std::lround(static_cast<float>(size) * scale)));
    };
    if (!m_target)
    {
        m_target = std::make_unique<Renderer::Framebuffer>(1);
        m_target->CreateColorAttachment(0, 0);
    }
    m_target->SetSize(scaled(presetState.renderContext.viewportSizeX), scaled(presetState.renderContext.viewportSizeY));

    m_target->BeginRenderPass(0, "raymarch", Renderer::Device::Rect{0, 0, m_target->Width(), m_target->Height()});
    m_quad.SetConstantColor({1.0f, 1.0f, 1.0f, 1.0f});
    m_shader->LoadVariables(presetState, perFrameContext);
    Renderer::Device::SetPipeline(m_quad.Pipeline(m_shader->Shader(), Renderer::Device::BlendState::Replace()));
    m_quad.Draw();
    Renderer::Framebuffer::EndRenderPass();
}

void RaymarchPass::Blend(Renderer::ShaderCache& shaderCache, bool flipVertical)
{
    if (!m_shader || !m_target)
    {
        return;
    }
    if (!m_blend)
    {
        m_blend = std::make_unique<Renderer::CopyTexture>();
    }
    m_blend->DrawPremultiplied(shaderCache, m_target->GetColorAttachmentTexture(0, 0), flipVertical);
}

auto RaymarchPass::Width() const -> int
{
    return m_shader && m_target ? m_target->Width() : 0;
}

auto RaymarchPass::Height() const -> int
{
    return m_shader && m_target ? m_target->Height() : 0;
}

auto RaymarchPass::Steps() const -> int
{
    return m_shader ? m_desc.steps : 0;
}

} // namespace MilkdropPreset
} // namespace libprojectM
