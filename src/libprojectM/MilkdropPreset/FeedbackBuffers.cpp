#include "FeedbackBuffers.hpp"

#include <Renderer/Device/RenderDevice.hpp>
#include <Renderer/ShaderCache.hpp>
#include <Renderer/Texture.hpp>
#include <Renderer/TextureManager.hpp>

#include <Utils.hpp>

#include <algorithm>
#include <cstdint>

namespace libprojectM {
namespace MilkdropPreset {

auto FeedbackBuffers::Find(const std::string& samplerName, int feedbackCount) -> std::optional<int>
{
    // "pm_fb1" itself reads as the prefix "pm" plus "fb1" to the texture manager; check it first.
    auto const lower = Utils::ToLower(samplerName);
    auto const unqualified = Utils::ToLower(Renderer::TextureManager::UnqualifiedTextureName(samplerName));
    for (int buffer = 1; buffer < feedbackCount; buffer++)
    {
        auto const name = Name(buffer);
        if (lower == name || unqualified == name)
        {
            return buffer;
        }
    }
    return std::nullopt;
}

auto FeedbackBuffers::Name(int buffer) -> std::string
{
    return "pm_fb" + std::to_string(buffer);
}

auto FeedbackBuffers::Descriptor(const std::string& samplerName, int buffer, const std::shared_ptr<Renderer::Texture>& texture,
                                 Renderer::TextureManager& textureManager) -> Renderer::TextureSamplerDescriptor
{
    auto const name = Name(buffer);
    // Unprefixed: bilinear and wrapped, like sampler_main.
    auto const sampler = Utils::ToLower(samplerName) == name ? textureManager.GetSampler("fw_" + name)
                                                             : textureManager.GetSampler(samplerName);
    return {texture, sampler, samplerName, name};
}

void FeedbackBuffers::Update(int feedbackCount, int extraBuffers, int width, int height, Renderer::FeedbackFormat format)
{
    extraBuffers = std::clamp(extraBuffers, 0, std::min(feedbackCount - 1, int{MaxExtraBuffers}));
    m_firstOutput = FirstOutput(feedbackCount);
    if (extraBuffers == m_count && width == m_width && height == m_height)
    {
        return;
    }

    m_count = extraBuffers;
    m_width = width;
    m_height = height;
    m_format = format;
    for (int index = 0; index < MaxExtraBuffers; index++)
    {
        auto& buffer = m_buffers.at(index);
        if (index >= m_count)
        {
            buffer = {};
            continue;
        }
        if (!buffer.written)
        {
            buffer.written = std::make_shared<Renderer::TextureAttachment>(Renderer::FeedbackTextureFormat(m_format), width, height);
            buffer.sampled = std::make_unique<Renderer::CopyTexture>();
            buffer.sampled->SetFormat(Renderer::FeedbackTextureFormat(m_format));
        }
        buffer.written->SetSize(width, height);
    }
    ClearWrittenImages();
}

void FeedbackBuffers::ClearWrittenImages()
{
    Renderer::Framebuffer framebuffer;
    framebuffer.SetSize(m_width, m_height);
    for (int index = 0; index < m_count; index++)
    {
        framebuffer.SetAttachment(0, 0, m_buffers.at(index).written, Renderer::Framebuffer::AttachmentStorage::External);
        auto pass = framebuffer.RenderPass(0, "clear feedback buffer");
        pass.load = Renderer::Device::LoadOp::Clear;
        pass.clearColor = {0.0f, 0.0f, 0.0f, 1.0f};
        Renderer::Device::Commands().BeginRenderPass(pass);
        Renderer::Device::Commands().EndRenderPass();
    }
}

void FeedbackBuffers::Flip(Renderer::ShaderCache& shaderCache, Renderer::CopyTexture::Path path)
{
    for (int index = 0; index < m_count; index++)
    {
        auto& buffer = m_buffers.at(index);
        buffer.sampled->SetPath(path);
        buffer.sampled->Draw(shaderCache, buffer.written->Texture(), nullptr, true, false);
    }
}

void FeedbackBuffers::Attach(Renderer::Framebuffer& framebuffer, int framebufferIndex) const
{
    for (int index = 0; index < m_count; index++)
    {
        framebuffer.SetAttachment(framebufferIndex, m_firstOutput + index, m_buffers.at(index).written,
                                  Renderer::Framebuffer::AttachmentStorage::External);
    }
}

void FeedbackBuffers::Detach(Renderer::Framebuffer& framebuffer, int framebufferIndex) const
{
    for (int index = 0; index < m_count; index++)
    {
        framebuffer.RemoveColorAttachment(framebufferIndex, m_firstOutput + index);
    }
}

auto FeedbackBuffers::SampledTextures() -> Textures
{
    if (!m_black)
    {
        constexpr std::array<uint8_t, 4> black{0, 0, 0, 255};
        m_black = std::make_shared<Renderer::Texture>("", black.data(), Renderer::Device::TextureTarget::Texture2D, 1, 1, 0,
                                                      Renderer::Device::TextureFormat::RGBA, false);
    }
    Textures textures;
    for (int index = 0; index < MaxExtraBuffers; index++)
    {
        auto const texture = index < m_count ? m_buffers.at(index).sampled->Texture() : nullptr;
        textures.at(index) = texture && !texture->Empty() ? texture : m_black;
    }
    return textures;
}

auto FeedbackBuffers::Count() const -> int
{
    return m_count;
}

auto FeedbackBuffers::MemoryBytes() const -> size_t
{
    constexpr size_t imagesPerBuffer{2};
    return static_cast<size_t>(m_count) * imagesPerBuffer * static_cast<size_t>(Renderer::FeedbackImageBytes(m_format, m_width, m_height));
}

} // namespace MilkdropPreset
} // namespace libprojectM
