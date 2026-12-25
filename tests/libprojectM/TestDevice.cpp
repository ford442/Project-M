#include "TestDevice.hpp"

#include "TestGl.hpp"

#include <projectM-4/projectM.h>

#include <ProjectMCWrapper.hpp>

#include <Renderer/Device/Gl/GlDevice.hpp>
#ifdef PROJECTM_WEBGPU
#include <Renderer/Device/Wgpu/WgpuDevice.hpp>
#endif

#include <gtest/gtest.h>

#include <cstdlib>
#include <cstring>
#include <utility>

namespace libprojectM {
namespace Test {

namespace Device = Renderer::Device;

auto TestDevice::IsWebGpu() -> bool
{
    const char* const name = std::getenv("PROJECTM_TEST_DEVICE");
    return name != nullptr && std::strcmp(name, "wgpu") == 0;
}

auto TestDevice::Create() -> std::unique_ptr<TestDevice>
{
    auto device = std::unique_ptr<TestDevice>(new TestDevice());
    if (IsWebGpu())
    {
#ifdef PROJECTM_WEBGPU
        device->m_webGpuContext = Device::Wgpu::WgpuContext::Create(nullptr, nullptr);
        if (device->m_webGpuContext != nullptr)
        {
            device->m_webGpuDevice = std::make_shared<Device::Wgpu::WgpuDevice>(device->m_webGpuContext);
            device->m_current.emplace(*device->m_webGpuDevice);
            return device;
        }
#endif
        ADD_FAILURE() << "PROJECTM_TEST_DEVICE=wgpu, but there is no WebGPU device";
        return nullptr;
    }

    if (!HeadlessGlContext::IsAvailable())
    {
        return nullptr;
    }
    device->m_glContext = std::make_unique<HeadlessGlContext>();
    if (!device->m_glContext->Valid() || !device->m_glContext->InitializeGlad())
    {
        return nullptr;
    }
    return device;
}

TestDevice::~TestDevice()
{
#ifdef PROJECTM_WEBGPU
    if (m_webGpuContext != nullptr)
    {
        EXPECT_EQ(TakeErrors(), 0U) << "WebGPU validation errors, see the log";
    }
#endif
}

auto TestDevice::TakeErrors() -> uint32_t
{
#ifdef PROJECTM_WEBGPU
    if (m_webGpuContext != nullptr)
    {
        m_webGpuContext->Submit();
        m_webGpuContext->Poll();
        const uint32_t count = m_webGpuContext->ErrorCount();
        return count - std::exchange(m_errorsTaken, count);
    }
#endif
    uint32_t count = 0;
    while (glGetError() != GL_NO_ERROR)
    {
        count++;
    }
    return count;
}

auto TestDevice::MakeCurrent() -> bool
{
    return m_glContext == nullptr || m_glContext->MakeCurrent();
}

auto TestDevice::CreateDevice() const -> std::unique_ptr<Device::IRenderDevice>
{
#ifdef PROJECTM_WEBGPU
    if (m_webGpuContext != nullptr)
    {
        return std::make_unique<Device::Wgpu::WgpuDevice>(m_webGpuContext);
    }
#endif
    return std::make_unique<Device::Gl::GlDevice>();
}

auto TestDevice::CreateInstance() -> projectm_handle
{
#ifdef PROJECTM_WEBGPU
    if (m_webGpuContext != nullptr)
    {
        return CreateWebGpuInstance(m_webGpuContext);
    }
#endif
    return projectm_create();
}

#ifdef PROJECTM_WEBGPU
auto TestDevice::CreateWebGpuInstance(const std::shared_ptr<Device::Wgpu::WgpuContext>& context, std::optional<uint32_t> seed) -> projectm_handle
{
    return reinterpret_cast<projectm_handle>(new projectMWrapper(seed, std::make_unique<Device::Wgpu::WgpuDevice>(context)));
}
#endif

TestTarget::TestTarget(int width, int height)
    : m_width(width)
    , m_height(height)
{
    auto& device = Device::Current();
    Device::TextureDesc texture;
    texture.width = width;
    texture.height = height;
    texture.format = Device::TextureFormat::RGBA8;
    m_texture = device.CreateTexture(texture, nullptr);
    Device::RenderTargetDesc target;
    target.color.at(0) = m_texture;
    m_target = device.CreateRenderTarget(target);
}

TestTarget::~TestTarget()
{
    Device::Current().DestroyRenderTarget(m_target);
    Device::Current().DestroyTexture(m_texture);
}

auto TestTarget::Read() const -> std::vector<uint8_t>
{
    std::vector<uint8_t> pixels(static_cast<size_t>(m_width) * static_cast<size_t>(m_height) * 4);
    Device::Commands().ReadPixels(m_target, Device::AttachmentPoint::Color0, {0, 0, m_width, m_height}, pixels.data());
    return pixels;
}

void TestTarget::Clear(const std::array<float, 4>& color, const std::optional<Device::Rect>& area)
{
    auto& commands = Device::Commands();
    Device::RenderPassDesc pass;
    pass.label = "test clear";
    pass.target = m_target;
    pass.scissor = area;
    commands.BeginRenderPass(pass);
    commands.Clear(Device::ClearColor, color);
    commands.EndRenderPass();
}

} // namespace Test
} // namespace libprojectM
