#include "Renderer/CopyTexture.hpp"
#include "Renderer/ShaderPrelude.hpp"
#include "Renderer/UniformBlocks.hpp"

#include "EngineContext.hpp"

#include <algorithm>

namespace libprojectM {
namespace Renderer {

/**
 * Ablation switch for benchmarking: the engine's CopyShaderPath render-path flag
 * (PROJECTM_COPY_SHADER_PATH=1, projectm_set_render_path_flags()) restores the pre-#179
 * behaviour where every texture copy is a fullscreen textured quad, so the framebuffer
 * blit path can be A/B'd against it on a single build. Per engine: two engines in one
 * process can take different paths. See docs/GRAPHICS_PERF_RECOVERY_PLAN.md.
 */
auto CopyTexture::DefaultPath() -> Path
{
    return EngineContext::Current().HasRenderPath(EngineContext::CopyShaderPath) ? Path::Shader : Path::Blit;
}

static constexpr char CopyTextureVertexShader[] = R"(
layout(location = 0) in vec2 position;
layout(location = 2) in vec2 tex_coord;

out vec2 fragment_tex_coord;

// _pm_copy (CopyUniforms), the same block in both stages.
layout(std140) uniform _pm_copy {
    mat4 vertex_transformation;
    int u_transparencyEnabled;
    float u_transparencyThreshold;
};

void main() {
    gl_Position = vec4(position, 0.0, 1.0) * vertex_transformation;
    fragment_tex_coord = tex_coord;
}
)";

static constexpr char CopyTextureFragmentShader[] = R"(
in vec2 fragment_tex_coord;

uniform sampler2D texture_sampler;
// _pm_copy (CopyUniforms), the same block in both stages.
layout(std140) uniform _pm_copy {
    mat4 vertex_transformation;
    int u_transparencyEnabled;
    float u_transparencyThreshold;
};

out vec4 color;

void main(){
    vec4 texColor = texture(texture_sampler, fragment_tex_coord);
    if (u_transparencyEnabled > 0) {
        // A preset's alpha channel is blend-mode leftovers, not coverage. Transparency
        // mode writes opaque pixels, or (0, 0, 0, 0) where it cuts one out: valid
        // premultiplied output, and the same pixels for straight alpha.
        float maxComponent = max(max(texColor.r, texColor.g), texColor.b);
        texColor = maxComponent < u_transparencyThreshold ? vec4(0.0) : vec4(texColor.rgb, 1.0);
    }
    color = texColor;
}

)";

CopyTexture::CopyTexture()
    : m_mesh(VertexBufferUsage::StaticDraw, false, true)
{
    m_framebuffer.CreateColorAttachment(0, 0);

    m_mesh.SetRenderPrimitiveType(Mesh::PrimitiveType::TriangleStrip);

    m_mesh.SetVertexCount(4);
    m_mesh.Vertices().Set({{-1.0, 1.0},
                           {1.0, 1.0},
                           {-1.0, -1.0},
                           {1.0, -1.0}});

    m_mesh.UVs().Set({{0.0, 1.0},
                      {1.0, 1.0},
                      {0.0, 0.0},
                      {1.0, 0.0}});

    m_mesh.Indices().Set({0, 1, 2, 3});

    m_mesh.Update();
}

CopyTexture::~CopyTexture()
{
    m_device->DestroyRenderTarget(m_blitReadFramebuffer);
    m_blitReadFramebuffer = {};
}

void CopyTexture::SetFormat(Device::TextureFormat format)
{
    const auto attachment = m_framebuffer.GetAttachment(0, TextureAttachment::AttachmentType::Color, 0);
    if (attachment && attachment->ColorFormat() != format)
    {
        m_framebuffer.CreateColorAttachment(0, 0, format);
    }
}

void CopyTexture::SetTransparencyMode(bool enabled)
{
    m_transparencyMode = enabled;
}

void CopyTexture::SetTransparencyThreshold(float threshold)
{
    m_transparencyThreshold = std::max(0.0f, threshold);
}

void CopyTexture::Draw(ShaderCache& shaderCache,
                       const std::shared_ptr<class Texture>& originalTexture,
                       bool flipVertical, bool flipHorizontal,
                       bool transparencyMode, float transparencyThreshold)
{
    if (originalTexture == nullptr)
    {
        return;
    }

    // Draw the texture to the current render pass's target.
    Copy(shaderCache, originalTexture->Handle(), flipVertical, flipHorizontal, transparencyMode, transparencyThreshold);
}

void CopyTexture::Draw(ShaderCache& shaderCache,
                       const std::shared_ptr<class Texture>& originalTexture,
                       const std::shared_ptr<class Texture>& targetTexture,
                       bool flipVertical, bool flipHorizontal)
{
    if (originalTexture == nullptr ||
        originalTexture->Empty() ||
        (targetTexture != nullptr && targetTexture->Empty()) ||
        originalTexture == targetTexture)
    {
        return;
    }

    if (targetTexture == nullptr)
    {
        UpdateTextureSize(originalTexture->Width(), originalTexture->Height());
    }
    else
    {
        UpdateTextureSize(targetTexture->Width(), targetTexture->Height());
    }

    if (m_width == 0 || m_height == 0)
    {
        return;
    }

    // Plain copy into our own attachment: a hardware blit does the same work (including the
    // flip) without a shader quad. Only valid when the internal texture is the destination.
    if (targetTexture == nullptr && TryBlit(originalTexture, flipVertical, flipHorizontal))
    {
        return;
    }

    std::shared_ptr<class Texture> internalTexture;

    if (targetTexture)
    {
        internalTexture = m_framebuffer.GetColorAttachmentTexture(0, 0);
        m_framebuffer.GetAttachment(0, TextureAttachment::AttachmentType::Color, 0)->Texture(targetTexture);
    }

    // Draw from unflipped texture
    m_framebuffer.BeginRenderPass(0, "copy");
    Copy(shaderCache, originalTexture->Handle(), flipVertical, flipHorizontal, false, 0.01f);
    Framebuffer::EndRenderPass();

    // Rebind our internal texture.
    if (targetTexture)
    {
        m_framebuffer.GetAttachment(0, TextureAttachment::AttachmentType::Color, 0)->Texture(internalTexture);
    }
}

void CopyTexture::Draw(ShaderCache& shaderCache,
                       const std::shared_ptr<class Texture>& originalTexture,
                       Framebuffer& framebuffer, int framebufferIndex,
                       bool flipVertical, bool flipHorizontal)
{
    if (originalTexture == nullptr                                               //
        || originalTexture->Empty()                                              //
        || framebuffer.GetColorAttachmentTexture(framebufferIndex, 0) == nullptr //
        || framebuffer.GetColorAttachmentTexture(framebufferIndex, 0)->Empty())
    {
        return;
    }

    UpdateTextureSize(framebuffer.Width(), framebuffer.Height());

    if (m_width == 0 || m_height == 0)
    {
        return;
    }

    if (!TryBlit(originalTexture, flipVertical, flipHorizontal))
    {
        // Draw from unflipped texture
        m_framebuffer.BeginRenderPass(0, "copy");
        Copy(shaderCache, originalTexture->Handle(), flipVertical, flipHorizontal, false, 0.01f);
        Framebuffer::EndRenderPass();
    }

    // Swap texture attachments
    auto tempAttachment = framebuffer.GetAttachment(framebufferIndex, TextureAttachment::AttachmentType::Color, 0);
    framebuffer.RemoveColorAttachment(framebufferIndex, 0);
    framebuffer.SetAttachment(framebufferIndex, 0, m_framebuffer.GetAttachment(0, TextureAttachment::AttachmentType::Color, 0));
    m_framebuffer.RemoveColorAttachment(0, 0);
    m_framebuffer.SetAttachment(0, 0, tempAttachment);
}

void CopyTexture::Draw(ShaderCache& shaderCache,
                       const std::shared_ptr<class Texture>& originalTexture,
                       const std::shared_ptr<class Texture>& targetTexture,
                       int left, int top, int width, int height)
{
    if (originalTexture == nullptr ||
        originalTexture->Empty() ||
        targetTexture == nullptr ||
        targetTexture->Empty() ||
        originalTexture == targetTexture)
    {
        return;
    }

    UpdateTextureSize(targetTexture->Width(), targetTexture->Height());

    if (m_width == 0 || m_height == 0)
    {
        return;
    }

    std::shared_ptr<class Texture> internalTexture;

    // Draw from original texture
    internalTexture = m_framebuffer.GetColorAttachmentTexture(0, 0);
    m_framebuffer.GetAttachment(0, TextureAttachment::AttachmentType::Color, 0)->Texture(targetTexture);

    m_framebuffer.BeginRenderPass(0, "copy");
    Copy(shaderCache, originalTexture->Handle(), left, top, width, height);
    Framebuffer::EndRenderPass();

    // Rebind our internal texture.
    m_framebuffer.GetAttachment(0, TextureAttachment::AttachmentType::Color, 0)->Texture(internalTexture);
}

void CopyTexture::Draw(ShaderCache& shaderCache,
                       Device::TextureHandle originalTexture,
                       int viewportWidth, int viewportHeight,
                       int left, int top, int width, int height)
{
    if (!originalTexture.Valid())
    {
        return;
    }

    if (viewportWidth == 0 || viewportHeight == 0)
    {
        return;
    }

    int oldWidth = m_width;
    int oldHeight = m_height;

    m_width = viewportWidth;
    m_height = viewportHeight;

    // Draw from original texture
    Copy(shaderCache, originalTexture, left, top, width, height);

    m_width = oldWidth;
    m_height = oldHeight;
}

void CopyTexture::DrawPremultiplied(ShaderCache& shaderCache, const std::shared_ptr<class Texture>& source, bool flipVertical)
{
    if (source == nullptr || source->Empty())
    {
        return;
    }
    if (!m_linearSampler)
    {
        m_linearSampler.emplace(Device::WrapMode::ClampToEdge, Device::FilterMode::Linear);
    }

    glm::mat4x4 flipMatrix(1.0);
    flipMatrix[1][1] = flipVertical ? -1.0 : 1.0;

    using Device::BlendFactor;
    BindShader(shaderCache, {true, {BlendFactor::One, BlendFactor::OneMinusSourceAlpha, BlendFactor::Zero, BlendFactor::One}});
    m_uniforms.Write(CopyUniforms{flipMatrix, 0, 0.01f});
    BindSource(source->Handle(), *m_linearSampler);

    m_mesh.Draw();
}

void CopyTexture::DrawOnto(const char* label, const std::function<void()>& draw)
{
    m_framebuffer.BeginRenderPass(0, label, Device::Rect{0, 0, m_width, m_height});
    draw();
    Framebuffer::EndRenderPass();
}

auto CopyTexture::Texture() -> std::shared_ptr<class Texture>
{
    return m_framebuffer.GetColorAttachmentTexture(0, 0);
}

void CopyTexture::UpdateTextureSize(int width, int height)
{
    if (m_width == width &&
        m_height == height)
    {
        return;
    }

    m_width = width;
    m_height = height;

    m_framebuffer.SetSize(m_width, m_height);
}

auto CopyTexture::TryBlit(const std::shared_ptr<class Texture>& originalTexture,
                          bool flipVertical, bool flipHorizontal) -> bool
{
    if (m_path.value_or(DefaultPath()) != Path::Blit || originalTexture == nullptr || originalTexture->Empty())
    {
        return false;
    }

    auto& commands = m_device->Commands();

    // The quad draw's pipeline has blending off (BindShader()), so a blit, which ignores
    // blending, gives the same pixels.

    // The quad path is clipped by the viewport, the blit path is not. Only take the blit when
    // the viewport covers the whole destination, so both produce the same pixels.
    const auto viewport = commands.Viewport();

    if (viewport.x > 0 || viewport.y > 0 || viewport.width < m_width || viewport.height < m_height)
    {
        return false;
    }

    // The source texture's own render target, for the blit to read from.
    const auto source = Device::RenderTargetDesc::Color(originalTexture->Handle(), "copy blit source");
    if (!m_blitReadFramebuffer.Valid())
    {
        m_blitReadFramebuffer = m_device->CreateRenderTarget(source);

        if (!m_blitReadFramebuffer.Valid())
        {
            return false;
        }
    }
    else
    {
        m_device->UpdateRenderTarget(m_blitReadFramebuffer, source);
    }

    using Device::AttachmentPoint;

    // Not every color format a preset texture can carry is color-renderable, and only
    // color-renderable formats can be blitted from. Fall back if the driver disagrees.
    if (!m_device->ValidateRenderTarget(m_blitReadFramebuffer).complete)
    {
        m_device->UpdateRenderTarget(m_blitReadFramebuffer, {});
        return false;
    }

    const int sourceWidth = originalTexture->Width();
    const int sourceHeight = originalTexture->Height();

    // A flip is expressed by inverting the destination rectangle, which a blit
    // supports natively — no extra pass and no shader involved.
    const int destinationLeft = flipHorizontal ? m_width : 0;
    const int destinationRight = flipHorizontal ? 0 : m_width;
    const int destinationBottom = flipVertical ? m_height : 0;
    const int destinationTop = flipVertical ? 0 : m_height;

    commands.Blit(m_blitReadFramebuffer, AttachmentPoint::Color0, {0, 0, sourceWidth, sourceHeight},
                  m_framebuffer.Target(0), {destinationLeft, destinationBottom, destinationRight - destinationLeft, destinationTop - destinationBottom},
                  Device::FilterMode::Nearest);

    // Don't keep the source texture attached; it is owned by another framebuffer and may be
    // resized or deleted while this instance is idle.
    m_device->UpdateRenderTarget(m_blitReadFramebuffer, {});

    return true;
}

void CopyTexture::Copy(ShaderCache& shaderCache, Device::TextureHandle source,
                       bool flipVertical, bool flipHorizontal,
                       bool transparencyMode, float transparencyThreshold)
{
    glm::mat4x4 flipMatrix(1.0);

    flipMatrix[0][0] = flipHorizontal ? -1.0 : 1.0;
    flipMatrix[1][1] = flipVertical ? -1.0 : 1.0;

    BindShader(shaderCache);
    m_uniforms.Write(CopyUniforms{flipMatrix, transparencyMode ? 1 : 0, transparencyThreshold});
    BindSource(source, m_sampler);

    m_mesh.Draw();
}

void CopyTexture::Copy(ShaderCache& shaderCache, Device::TextureHandle source,
                       int left, int top, int width, int height)
{
    glm::mat4x4 translationMatrix(1.0);
    translationMatrix[0][0] = static_cast<float>(width) / static_cast<float>(m_width);
    translationMatrix[1][1] = static_cast<float>(height) / static_cast<float>(m_height);

    translationMatrix[3][0] = static_cast<float>(left) / static_cast<float>(m_width);
    translationMatrix[3][1] = static_cast<float>(top) / static_cast<float>(m_height);

    BindShader(shaderCache);
    m_uniforms.Write(CopyUniforms{translationMatrix, 0, 0.01f});
    BindSource(source, m_sampler);

    m_mesh.Draw();
}

void CopyTexture::BindSource(Device::TextureHandle source, const Sampler& sampler)
{
    // texture_sampler (unit 0) reads the source.
    Device::BindGroupDesc group;
    group.AddTexture({0, Device::TextureTarget::Texture2D, source, sampler.Handle()});
    m_device->Commands().SetBindGroup(group, {});
}

std::shared_ptr<Shader> CopyTexture::BindShader(ShaderCache& shaderCache, const Device::BlendState& blend)
{
    auto shader = m_shader.lock();

    if (!shader)
    {
        shader = shaderCache.Get("copy_texture");
    }

    if (!shader)
    {
        std::string vertexShader(kShaderPrelude);
        std::string fragmentShader(kShaderPrelude);
        vertexShader.append(CopyTextureVertexShader);
        fragmentShader.append(CopyTextureFragmentShader);

        shader = std::make_shared<Shader>();
        shader->CompileProgram(vertexShader, fragmentShader, Device::BindGroupLayoutDesc{}.AddTexture("texture_sampler", 0));

        m_shader = shader;
        shaderCache.Insert("copy_texture", shader);
    }

    Device::SetPipeline(*m_device, m_mesh.Pipeline(*shader, blend));

    return shader;
}

} // namespace Renderer
} // namespace libprojectM
