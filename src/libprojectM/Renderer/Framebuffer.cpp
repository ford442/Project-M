#include "Renderer/Framebuffer.hpp"

#include <Logging.hpp>

#include <array>
#include <atomic>
#include <cstdio>
#include <string>

namespace libprojectM {
namespace Renderer {

std::atomic<int> Framebuffer::s_liveInstanceCount{0};

namespace {

using Device::AttachmentPoint;

auto AttachmentPointFor(TextureAttachment::AttachmentType type, int attachmentIndex) -> AttachmentPoint
{
    switch (type)
    {
        case TextureAttachment::AttachmentType::Color:
            break;
        case TextureAttachment::AttachmentType::Depth:
            return AttachmentPoint::Depth;
        case TextureAttachment::AttachmentType::Stencil:
            return AttachmentPoint::Stencil;
        case TextureAttachment::AttachmentType::DepthStencil:
            return AttachmentPoint::DepthStencil;
    }
    return Device::ColorAttachment(attachmentIndex);
}

} // anonymous namespace

Framebuffer::Framebuffer()
    : Framebuffer(1)
{
}

Framebuffer::Framebuffer(int framebufferCount)
{
    ++s_liveInstanceCount;
    m_framebufferIds.resize(framebufferCount);
    for (int index = 0; index < framebufferCount; index++)
    {
        m_framebufferIds[index] = m_device->CreateRenderTarget({});
        m_attachments.emplace(index, AttachmentsPerSlot());
    }
}

Framebuffer::~Framebuffer()
{
    --s_liveInstanceCount;
    if (!m_framebufferIds.empty())
    {
        // Delete FBOs first — this also releases driver references to attached textures.
        for (const auto framebuffer : m_framebufferIds)
        {
            m_device->DestroyRenderTarget(framebuffer);
        }
        m_framebufferIds.clear();

        m_attachments.clear();
    }
}

auto Framebuffer::Count() const -> int
{
    return static_cast<int>(m_framebufferIds.size());
}

auto Framebuffer::LiveInstanceCount() -> int
{
    return s_liveInstanceCount.load();
}

auto Framebuffer::Target(int framebufferIndex) const -> Device::RenderTargetHandle
{
    if (framebufferIndex < 0 || framebufferIndex >= static_cast<int>(m_framebufferIds.size()))
    {
        return {};
    }

    return m_framebufferIds.at(framebufferIndex);
}

auto Framebuffer::RenderPass(int framebufferIndex, const char* label, std::optional<Device::Rect> viewport) const -> Device::RenderPassDesc
{
    Device::RenderPassDesc pass;
    if (framebufferIndex >= 0 && framebufferIndex < static_cast<int>(m_framebufferIds.size()))
    {
        pass.target = m_framebufferIds.at(framebufferIndex);
    }
    pass.viewport = viewport;
    pass.label = label;
    return pass;
}

void Framebuffer::BeginRenderPass(int framebufferIndex, const char* label, std::optional<Device::Rect> viewport)
{
    if (framebufferIndex < 0 || framebufferIndex >= static_cast<int>(m_framebufferIds.size()))
    {
        return;
    }

    m_device->Commands().BeginRenderPass(RenderPass(framebufferIndex, label, viewport));
}

void Framebuffer::EndRenderPass()
{
    Device::Commands().EndRenderPass();
}

bool Framebuffer::SetSize(int width, int height)
{
    if (width == 0 || height == 0 ||
        (width == m_width && height == m_height))
    {
        return false;
    }

    m_width = width;
    m_height = height;

    for (auto& attachments : m_attachments)
    {
        const auto& externalSlots = m_externalAttachments[attachments.first];
        for (auto& texture : attachments.second)
        {
            if (externalSlots.count(texture.first) != 0)
            {
                // Caller-managed storage: never reallocate or re-point it here.
                continue;
            }
            // Destroys the old texture and creates a new one.
            texture.second->SetSize(width, height);
        }
        UpdateRenderTarget(attachments.first);
        EnsureComplete(attachments.first);
    }

    return true;
}

auto Framebuffer::Width() const -> int
{
    return m_width;
}

auto Framebuffer::Height() const -> int
{
    return m_height;
}

auto Framebuffer::GetAttachment(int framebufferIndex, TextureAttachment::AttachmentType type, int attachmentIndex) const -> std::shared_ptr<TextureAttachment>
{
    if (framebufferIndex < 0 || framebufferIndex >= static_cast<int>(m_framebufferIds.size()))
    {
        return {};
    }

    const auto& framebufferAttachments = m_attachments.at(framebufferIndex);
    const auto textureType = AttachmentPointFor(type, attachmentIndex);

    if (framebufferAttachments.find(textureType) == framebufferAttachments.end()) {
        return {};
    }

    return framebufferAttachments.at(textureType);
}

void Framebuffer::SetAttachment(int framebufferIndex, int attachmentIndex, const std::shared_ptr<TextureAttachment>& attachment,
                                AttachmentStorage storage)
{
    if (!attachment)
    {
        return;
    }

    if (framebufferIndex < 0 || framebufferIndex >= static_cast<int>(m_framebufferIds.size()))
    {
        return;
    }

    const auto textureType = AttachmentPointFor(attachment->Type(), attachmentIndex);

    // insert_or_assign, not insert: re-attaching to an existing slot must replace the
    // tracked attachment, otherwise the render target and m_attachments disagree and
    // GetColorAttachmentTexture() keeps returning the previous texture.
    m_attachments.at(framebufferIndex).insert_or_assign(textureType, attachment);
    if (storage == AttachmentStorage::External)
    {
        m_externalAttachments[framebufferIndex].insert(textureType);
    }
    else
    {
        m_externalAttachments[framebufferIndex].erase(textureType);
    }

    UpdateRenderTarget(framebufferIndex);
}

void Framebuffer::CreateColorAttachment(int framebufferIndex, int attachmentIndex)
{
    CreateColorAttachment(framebufferIndex, attachmentIndex, Device::TextureFormat::RGBA);
}

void Framebuffer::CreateColorAttachment(int framebufferIndex, int attachmentIndex, Device::TextureFormat format)
{
    if (framebufferIndex < 0 || framebufferIndex >= static_cast<int>(m_framebufferIds.size()))
    {
        return;
    }

    AddOwnedAttachment(framebufferIndex, Device::ColorAttachment(attachmentIndex),
                       std::make_shared<TextureAttachment>(format, m_width, m_height));
}

void Framebuffer::RemoveColorAttachment(int framebufferIndex, int attachmentIndex)
{
    RemoveAttachment(framebufferIndex, Device::ColorAttachment(attachmentIndex));
}

auto Framebuffer::GetColorAttachmentTexture(int framebufferIndex, int attachmentIndex) const -> std::shared_ptr<class Texture>
{
    if (framebufferIndex < 0 || framebufferIndex >= static_cast<int>(m_framebufferIds.size()))
    {
        return {};
    }

    const auto& attachment = m_attachments.at(framebufferIndex);
    const auto point = Device::ColorAttachment(attachmentIndex);
    if (attachment.find(point) == attachment.end())
    {
        return {};
    }

    return attachment.at(point)->Texture();
}

void Framebuffer::CreateDepthAttachment(int framebufferIndex)
{
    if (framebufferIndex < 0 || framebufferIndex >= static_cast<int>(m_framebufferIds.size()))
    {
        return;
    }

    AddOwnedAttachment(framebufferIndex, AttachmentPoint::Depth,
                       std::make_shared<TextureAttachment>(TextureAttachment::AttachmentType::Depth, m_width, m_height));
}

void Framebuffer::RemoveDepthAttachment(int framebufferIndex)
{
    RemoveAttachment(framebufferIndex, AttachmentPoint::Depth);
}

void Framebuffer::CreateStencilAttachment(int framebufferIndex)
{
    if (framebufferIndex < 0 || framebufferIndex >= static_cast<int>(m_framebufferIds.size()))
    {
        return;
    }

    AddOwnedAttachment(framebufferIndex, AttachmentPoint::Stencil,
                       std::make_shared<TextureAttachment>(TextureAttachment::AttachmentType::Stencil, m_width, m_height));
}

void Framebuffer::RemoveStencilAttachment(int framebufferIndex)
{
    RemoveAttachment(framebufferIndex, AttachmentPoint::Stencil);
}

void Framebuffer::CreateDepthStencilAttachment(int framebufferIndex)
{
    if (framebufferIndex < 0 || framebufferIndex >= static_cast<int>(m_framebufferIds.size()))
    {
        return;
    }

    AddOwnedAttachment(framebufferIndex, AttachmentPoint::DepthStencil,
                       std::make_shared<TextureAttachment>(TextureAttachment::AttachmentType::DepthStencil, m_width, m_height));
}

void Framebuffer::RemoveDepthStencilAttachment(int framebufferIndex)
{
    RemoveAttachment(framebufferIndex, AttachmentPoint::DepthStencil);
}

void Framebuffer::AddOwnedAttachment(int framebufferIndex, AttachmentPoint point, std::shared_ptr<TextureAttachment> textureAttachment)
{
    m_attachments.at(framebufferIndex).insert_or_assign(point, std::move(textureAttachment));
    m_externalAttachments[framebufferIndex].erase(point);

    UpdateRenderTarget(framebufferIndex);
    EnsureComplete(framebufferIndex);
}

void Framebuffer::EnsureComplete(int framebufferIndex)
{
    if (m_width <= 0 || m_height <= 0)
    {
        return; // nothing is allocated yet; SetSize() checks once it is
    }

    // A slot still being assembled (only a depth or stencil attachment so far) is
    // incomplete by definition; check targets that have a color attachment to draw to.
    const auto& slotAttachments = m_attachments.at(framebufferIndex);
    bool hasColor = false;
    for (const auto& entry : slotAttachments)
    {
        hasColor = hasColor || entry.second->Type() == TextureAttachment::AttachmentType::Color;
    }
    if (!hasColor)
    {
        return;
    }

    const auto target = m_framebufferIds.at(framebufferIndex);
    const auto status = m_device->ValidateRenderTarget(target);
    if (status.complete)
    {
        return;
    }

    // Typically an RGBA16F/RGBA32F (HDR) or sRGB color target the driver cannot render to.
    // Drawing into it silently produces nothing, so swap every owned color attachment that
    // is not already RGBA8 for an RGBA8 one: the picture loses precision, not everything.
    bool replaced = false;
    const auto& externalSlots = m_externalAttachments[framebufferIndex];
    for (auto& [point, attachment] : m_attachments.at(framebufferIndex))
    {
        if (externalSlots.count(point) != 0 || attachment->Type() != TextureAttachment::AttachmentType::Color)
        {
            continue;
        }
        const auto format = attachment->ColorFormat();
        if (format && (*format == Device::TextureFormat::RGBA8 || *format == Device::TextureFormat::RGBA))
        {
            continue;
        }
        attachment = std::make_shared<TextureAttachment>(Device::TextureFormat::RGBA8, m_width, m_height);
        replaced = true;
    }
    if (replaced)
    {
        UpdateRenderTarget(framebufferIndex);
    }

    char code[16];
    std::snprintf(code, sizeof(code), "0x%04X", static_cast<unsigned>(status.code));
    if (!replaced)
    {
        LOG_ERROR(std::string("[Framebuffer] Render target is incomplete (status ") + code + ") and its color attachments are already RGBA8.");
        return;
    }
    if (m_device->ValidateRenderTarget(target).complete)
    {
        LOG_WARN(std::string("[Framebuffer] Render target is incomplete (status ") + code + ") with its color format; fell back to RGBA8.");
    }
    else
    {
        LOG_ERROR(std::string("[Framebuffer] Render target is incomplete (status ") + code + ") even after falling back to RGBA8.");
    }
}

auto Framebuffer::TargetDesc(int framebufferIndex) const -> Device::RenderTargetDesc
{
    Device::RenderTargetDesc desc;
    // Textures are only attached while the framebuffer has a size (before that they have no storage).
    if (m_width <= 0 || m_height <= 0)
    {
        return desc;
    }
    for (const auto& [point, attachment] : m_attachments.at(framebufferIndex))
    {
        if (attachment && attachment->Texture())
        {
            desc.SetAttachment(point, attachment->Texture()->Handle());
        }
    }
    return desc;
}

void Framebuffer::UpdateRenderTarget(int framebufferIndex)
{
    if (framebufferIndex < 0 || framebufferIndex >= static_cast<int>(m_framebufferIds.size()))
    {
        return;
    }
    m_device->UpdateRenderTarget(m_framebufferIds.at(framebufferIndex), TargetDesc(framebufferIndex));
}

void Framebuffer::RemoveAttachment(int framebufferIndex, AttachmentPoint attachmentType)
{
    if (framebufferIndex < 0 || framebufferIndex >= static_cast<int>(m_framebufferIds.size()))
    {
        return;
    }

    m_attachments.at(framebufferIndex).erase(attachmentType);
    m_externalAttachments[framebufferIndex].erase(attachmentType);

    UpdateRenderTarget(framebufferIndex);
}

} // namespace Renderer
} // namespace libprojectM
