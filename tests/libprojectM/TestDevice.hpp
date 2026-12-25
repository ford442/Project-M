/**
 * @file TestDevice.hpp
 * @brief The render device GPU tests run on.
 *
 * A headless GL context, or with PROJECTM_TEST_DEVICE=wgpu (ENABLE_WEBGPU builds) a WebGPU
 * device on the default adapter. A suite that only draws through Renderer::Device and the C API
 * runs on both; tests/libprojectM/CMakeLists.txt lists the ones CTest repeats on WebGPU.
 */
#pragma once

#include "HeadlessGlContext.hpp"

#include <Renderer/Device/RenderDevice.hpp>

#include <projectM-4/types.h>

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace libprojectM {

namespace Renderer {
namespace Device {
namespace Wgpu {
class WgpuContext;
class WgpuDevice;
} // namespace Wgpu
} // namespace Device
} // namespace Renderer

namespace Test {

class TestDevice
{
public:
    /**
     * @brief Creates the device and makes it Renderer::Device::Current() on this thread.
     * @return nullptr if there is no display or adapter to create it on: skip the test. Fails the
     *         test instead for WebGPU, which only runs where it was asked for.
     */
    static auto Create() -> std::unique_ptr<TestDevice>;

    /// Whether PROJECTM_TEST_DEVICE asks for WebGPU.
    static auto IsWebGpu() -> bool;

    ~TestDevice();
    TestDevice(const TestDevice&) = delete;
    auto operator=(const TestDevice&) -> TestDevice& = delete;

    /// Makes the GL context current again after another test's; nothing on WebGPU.
    auto MakeCurrent() -> bool;

    /// A second device on the same context, for a test that changes a device's own state.
    auto CreateDevice() const -> std::unique_ptr<Renderer::Device::IRenderDevice>;

    /// Creates an instance that renders with this device, or nullptr (skip the test).
    auto CreateInstance() -> projectm_handle;

    /// Creates an instance on a WebGPU context (ENABLE_WEBGPU builds only).
    static auto CreateWebGpuInstance(const std::shared_ptr<Renderer::Device::Wgpu::WgpuContext>& context,
                                     std::optional<uint32_t> seed = std::nullopt) -> projectm_handle;

    /// The number of GL errors, or WebGPU validation errors, since the last call.
    auto TakeErrors() -> uint32_t;

    /// The WebGPU context, or nullptr on GL.
    auto WebGpuContext() const -> const std::shared_ptr<Renderer::Device::Wgpu::WgpuContext>&
    {
        return m_webGpuContext;
    }

private:
    TestDevice() = default;

    std::unique_ptr<HeadlessGlContext> m_glContext;
    std::shared_ptr<Renderer::Device::Wgpu::WgpuContext> m_webGpuContext;
    std::shared_ptr<Renderer::Device::Wgpu::WgpuDevice> m_webGpuDevice;
    std::optional<Renderer::Device::ScopedDevice> m_current;
    uint32_t m_errorsTaken{0};
};

/**
 * @brief An RGBA8 render target on the current device, like a host's framebuffer.
 */
class TestTarget
{
public:
    TestTarget(int width, int height);
    ~TestTarget();
    TestTarget(const TestTarget&) = delete;
    auto operator=(const TestTarget&) -> TestTarget& = delete;

    /// For the C API's framebuffer arguments.
    auto Id() const -> uint32_t
    {
        return m_target.id;
    }

    auto Handle() const -> Renderer::Device::RenderTargetHandle
    {
        return m_target;
    }

    auto Texture() const -> Renderer::Device::TextureHandle
    {
        return m_texture;
    }

    /// The pixels, RGBA, bottom row first.
    auto Read() const -> std::vector<uint8_t>;

    /// Fills the target, or @a area of it, with a colour.
    void Clear(const std::array<float, 4>& color, const std::optional<Renderer::Device::Rect>& area = std::nullopt);

private:
    int m_width;
    int m_height;
    Renderer::Device::TextureHandle m_texture;
    Renderer::Device::RenderTargetHandle m_target;
};

} // namespace Test
} // namespace libprojectM
