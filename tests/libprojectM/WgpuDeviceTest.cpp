/**
 * @file WgpuDeviceTest.cpp
 * @brief The WebGPU device against the GL one (docs/RENDER_DEVICE.md "The WebGPU backend").
 *
 * The Parity tests draw the same commands on both devices and compare the pixels, for what WebGPU
 * has no direct equivalent of: line loops, triangle fans, mirrored and scaled blits, two-channel and
 * float uploads, rewriting a buffer between two draws, and every built-in transition. They need an
 * OpenGL context too and skip without one. The rest covers projectM-4/render_webgpu.h.
 *
 * Only in ENABLE_WEBGPU builds. Skips without a WebGPU adapter, unless PROJECTM_TEST_DEVICE=wgpu.
 */

#include "HeadlessGlContext.hpp"
#include "TestDevice.hpp"

#include <Preset.hpp>
#include <RandomSeed.hpp>
#include <Renderer/Device/Gl/GlDevice.hpp>
#include <Renderer/Device/Wgpu/WgpuDevice.hpp>
#include <Renderer/PresetTransition.hpp>
#include <Renderer/ShaderPrelude.hpp>
#include <Renderer/TextureManager.hpp>
#include <Renderer/TransitionShaderManager.hpp>

#include <projectM-4/projectM.h>
#include <projectM-4/projectm_perf.h>
#include <projectM-4/render_webgpu.h>

#include <glm/gtc/packing.hpp>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace {

namespace Device = libprojectM::Renderer::Device;
using libprojectM::Renderer::PresetTransition;
using libprojectM::Renderer::Texture;
using libprojectM::Renderer::TransitionBlendMode;
using libprojectM::Renderer::TransitionShaderManager;
using libprojectM::Test::HeadlessGlContext;
using libprojectM::Test::TestDevice;
using libprojectM::Test::TestTarget;

constexpr int kWidth = 96;
constexpr int kHeight = 64;

using Image = std::vector<uint8_t>;

/// The largest difference of two images in any channel.
auto MaxDifference(const Image& a, const Image& b) -> int
{
    if (a.size() != b.size())
    {
        return 256;
    }
    int largest = 0;
    for (size_t i = 0; i < a.size(); i++)
    {
        largest = std::max(largest, std::abs(static_cast<int>(a[i]) - static_cast<int>(b[i])));
    }
    return largest;
}

auto Pixel(const Image& image, int x, int y) -> std::array<int, 4>
{
    const auto offset = static_cast<size_t>(y * kWidth + x) * 4;
    return {image.at(offset), image.at(offset + 1), image.at(offset + 2), image.at(offset + 3)};
}

/// A program that draws positions in one colour, in both languages.
class PositionProgram
{
public:
    explicit PositionProgram(Device::IRenderDevice& device)
        : m_device(device)
        , m_program(device.CreateProgram())
    {
        const std::string prelude = libprojectM::Renderer::kShaderPrelude;
        Device::ShaderModuleDesc module;
        module.sources.push_back({libprojectM::Renderer::kShaderLanguage,
                                  prelude + "layout(location = 0) in vec2 position;\n"
                                            "void main() { gl_Position = vec4(position, 0.0, 1.0); gl_PointSize = 1.0; }",
                                  prelude + "out vec4 color;\nvoid main() { color = vec4(1.0, 0.5, 0.0, 1.0); }"});
        module.sources.push_back({Device::ShaderLanguage::Wgsl,
                                  "@vertex fn vs_main(@location(0) position: vec2f) -> @builtin(position) vec4f"
                                  " { return vec4f(position.x, -position.y, 0.5, 1.0); }",
                                  "@fragment fn fs_main() -> @location(0) vec4f { return vec4f(1.0, 0.5, 0.0, 1.0); }"});
        const auto result = device.FinishCompileProgram(m_program, device.BeginCompileProgram(m_program, module));
        EXPECT_EQ(result.status, Device::ProgramCompileResult::Status::Ok) << result.log;
    }

    ~PositionProgram()
    {
        m_device.DestroyProgram(m_program);
    }

    PositionProgram(const PositionProgram&) = delete;
    auto operator=(const PositionProgram&) -> PositionProgram& = delete;

    auto Pipeline(Device::PrimitiveType topology) const -> Device::PipelineDesc
    {
        Device::PipelineDesc pipeline;
        pipeline.shader = m_program;
        pipeline.topology = topology;
        pipeline.vertexLayout.AddBuffer(0, 2, 2 * sizeof(float));
        return pipeline;
    }

private:
    Device::IRenderDevice& m_device;
    Device::ProgramHandle m_program;
};

/// Pixel coordinates to clip space.
auto ToClipSpace(std::vector<float> points) -> std::vector<float>
{
    for (size_t i = 0; i < points.size(); i++)
    {
        points[i] = points[i] / (static_cast<float>(i % 2 == 0 ? kWidth : kHeight) / 2.0f) - 1.0f;
    }
    return points;
}

auto TargetPass(const TestTarget& target, Device::LoadOp load) -> Device::RenderPassDesc
{
    Device::RenderPassDesc pass;
    pass.target = target.Handle();
    pass.viewport = Device::Rect{0, 0, kWidth, kHeight};
    pass.load = load;
    pass.label = "test draw";
    return pass;
}

/// A gradient with different values in every channel and in every quarter, bottom row first.
auto Gradient(int width, int height) -> Image
{
    Image pixels(static_cast<size_t>(width) * static_cast<size_t>(height) * 4);
    for (int y = 0; y < height; y++)
    {
        for (int x = 0; x < width; x++)
        {
            auto* const pixel = &pixels[static_cast<size_t>(y * width + x) * 4];
            pixel[0] = static_cast<uint8_t>(x * 255 / (width - 1));
            pixel[1] = static_cast<uint8_t>(y * 255 / (height - 1));
            pixel[2] = x < width / 2 ? 200 : 30;
            pixel[3] = 255;
        }
    }
    return pixels;
}

class GradientPreset : public libprojectM::Preset
{
public:
    explicit GradientPreset(float phase)
    {
        Image pixels(static_cast<size_t>(kWidth) * kHeight * 4, 255);
        for (int y = 0; y < kHeight; y++)
        {
            for (int x = 0; x < kWidth; x++)
            {
                for (int channel = 0; channel < 3; channel++)
                {
                    const float angle = (static_cast<float>(x) + 0.7f * static_cast<float>(y)) * 0.2f + 2.0f * static_cast<float>(channel) + phase;
                    pixels[static_cast<size_t>((y * kWidth + x) * 4 + channel)] = static_cast<uint8_t>(128.0f + 127.0f * std::sin(angle));
                }
            }
        }
        m_texture = std::make_shared<Texture>("gradient", pixels.data(), Device::TextureTarget::Texture2D, kWidth, kHeight, 0, Device::TextureFormat::RGBA, false);
    }

    void Initialize(const libprojectM::Renderer::RenderContext&) override
    {
    }
    void RenderFrame(const libprojectM::Audio::FrameAudioData&, const libprojectM::Renderer::RenderContext&) override
    {
    }
    auto OutputTexture() const -> std::shared_ptr<Texture> override
    {
        return m_texture;
    }
    void DrawInitialImage(const std::shared_ptr<Texture>&, const libprojectM::Renderer::RenderContext&) override
    {
    }
    auto FramebufferPass() const -> std::optional<Device::RenderPassDesc> override
    {
        return std::nullopt;
    }

private:
    std::shared_ptr<Texture> m_texture;
};

} // namespace

class WgpuDeviceTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        m_context = Device::Wgpu::WgpuContext::Create(nullptr, nullptr);
        if (m_context == nullptr)
        {
            ASSERT_FALSE(TestDevice::IsWebGpu()) << "PROJECTM_TEST_DEVICE=wgpu, but there is no WebGPU adapter";
            GTEST_SKIP() << "no WebGPU adapter";
        }
        m_wgpu = std::make_unique<Device::Wgpu::WgpuDevice>(m_context);
    }

    void TearDown() override
    {
        if (m_context != nullptr && !m_context->Lost())
        {
            m_context->Submit();
            EXPECT_EQ(m_context->ErrorCount(), 0U) << "WebGPU validation errors, see the log";
        }
    }

    std::shared_ptr<Device::Wgpu::WgpuContext> m_context;
    std::unique_ptr<Device::Wgpu::WgpuDevice> m_wgpu;
};

class WgpuDeviceParityTest : public WgpuDeviceTest
{
protected:
    void SetUp() override
    {
        ASSERT_NO_FATAL_FAILURE(WgpuDeviceTest::SetUp());
        if (m_context == nullptr)
        {
            return;
        }
        if (HeadlessGlContext::IsAvailable())
        {
            m_glContext = std::make_unique<HeadlessGlContext>();
        }
        if (m_glContext == nullptr || !m_glContext->Valid() || !m_glContext->InitializeGlad())
        {
            ASSERT_FALSE(TestDevice::IsWebGpu()) << "PROJECTM_TEST_DEVICE=wgpu, but there is no OpenGL context to compare with";
            GTEST_SKIP() << "no OpenGL context to compare with";
        }
        m_gl = std::make_unique<Device::Gl::GlDevice>();
    }

    /// Runs @a draw on both devices, each time as the current one, and expects the same image.
    void ExpectSame(const std::function<Image(Device::IRenderDevice&)>& draw, int tolerance = 0)
    {
        Image gl;
        Image wgpu;
        {
            Device::ScopedDevice current(*m_gl);
            gl = draw(*m_gl);
        }
        {
            Device::ScopedDevice current(*m_wgpu);
            wgpu = draw(*m_wgpu);
        }
        EXPECT_NE(std::set<uint8_t>(gl.begin(), gl.end()).size(), 1U) << "nothing was drawn";
        EXPECT_LE(MaxDifference(gl, wgpu), tolerance);
    }

    std::unique_ptr<HeadlessGlContext> m_glContext;
    std::unique_ptr<Device::Gl::GlDevice> m_gl;
};

// How oblique lines are rasterized is up to the WebGPU implementation (tests/webgpu/gl-raster-layer),
// so these have only horizontal, vertical and diagonal ones.
TEST_F(WgpuDeviceParityTest, EveryTopologyCoversTheSamePixels)
{
    struct Case {
        Device::PrimitiveType topology;
        const char* name;
        std::vector<float> points;
    };
    const std::vector<Case> cases{
        {Device::PrimitiveType::Points, "points", {4.5f, 4.5f, 10.2f, 7.7f, 95.5f, 63.5f, 0.5f, 0.5f}},
        {Device::PrimitiveType::Lines, "lines", {4, 4, 12, 4, 20, 20, 28, 28}},
        {Device::PrimitiveType::LineStrip, "line strip", {4, 4, 12, 4, 12, 20, 28, 36}},
        {Device::PrimitiveType::LineLoop, "line loop", {10, 10, 40, 10, 40, 30, 10, 30}},
        {Device::PrimitiveType::Triangles, "triangles", {4, 4, 40, 9, 21, 33, 60, 60, 50, 40, 90, 44}},
        {Device::PrimitiveType::TriangleStrip, "triangle strip", {4, 4, 30, 6, 7, 40, 50, 55}},
        {Device::PrimitiveType::TriangleFan, "triangle fan", {30, 30, 60, 32, 50, 50, 25, 58, 5, 40, 8, 10}},
    };
    for (const auto& [topology, name, points] : cases)
    {
        SCOPED_TRACE(name);
        const auto vertices = ToClipSpace(points);
        ExpectSame([&](Device::IRenderDevice& device) {
            TestTarget target(kWidth, kHeight);
            PositionProgram program(device);
            const auto buffer = device.CreateBuffer({Device::BufferKind::Vertex, vertices.size() * sizeof(float)}, vertices.data());
            std::vector<uint32_t> order(points.size() / 2);
            for (size_t i = 0; i < order.size(); i++)
            {
                order[i] = static_cast<uint32_t>(i);
            }
            const auto indices = device.CreateBuffer({Device::BufferKind::Index, order.size() * sizeof(uint32_t)}, order.data());
            Device::VertexInputDesc inputDesc;
            inputDesc.vertexBuffers[0] = buffer;
            inputDesc.indexBuffer = indices;
            const auto input = device.CreateVertexInput(inputDesc);

            // Once as they are, once indexed, in the two halves of the comparison.
            Image images;
            for (const bool indexed : {false, true})
            {
                auto& commands = device.Commands();
                commands.BeginRenderPass(TargetPass(target, Device::LoadOp::Clear));
                Device::SetPipeline(device, program.Pipeline(topology));
                commands.SetVertexInput(input);
                if (indexed)
                {
                    commands.DrawIndexed(static_cast<int>(order.size()));
                }
                else
                {
                    commands.Draw(0, static_cast<int>(order.size()));
                }
                commands.EndRenderPass();
                const auto image = target.Read();
                images.insert(images.end(), image.begin(), image.end());
            }
            device.DestroyVertexInput(input);
            device.DestroyBuffer(indices);
            device.DestroyBuffer(buffer);
            return images;
        });
    }
}

TEST_F(WgpuDeviceParityTest, ABufferRewrittenBetweenTwoDrawsServesBoth)
{
    ExpectSame([](Device::IRenderDevice& device) {
        TestTarget target(kWidth, kHeight);
        PositionProgram program(device);
        const Device::BufferDesc desc{Device::BufferKind::Vertex, 6 * sizeof(float), Device::BufferUsage::StreamDraw};
        const auto buffer = device.CreateBuffer(desc, nullptr);
        Device::VertexInputDesc inputDesc;
        inputDesc.vertexBuffers[0] = buffer;
        const auto input = device.CreateVertexInput(inputDesc);

        auto& commands = device.Commands();
        commands.BeginRenderPass(TargetPass(target, Device::LoadOp::Clear));
        Device::SetPipeline(device, program.Pipeline(Device::PrimitiveType::Triangles));
        commands.SetVertexInput(input);
        // Replaced as a whole, then in part: every draw sees the contents of its own time.
        const auto first = ToClipSpace({2, 2, 20, 2, 2, 20});
        const auto second = ToClipSpace({40, 2, 60, 2, 40, 20});
        const auto apex = ToClipSpace({80, 60});
        device.UpdateBuffer(buffer, desc, first.data());
        commands.Draw(0, 3);
        device.UpdateBuffer(buffer, desc, second.data());
        commands.Draw(0, 3);
        device.WriteBuffer(buffer, 4 * sizeof(float), apex.data(), 2 * sizeof(float));
        commands.Draw(0, 3);
        commands.EndRenderPass();

        const auto image = target.Read();
        EXPECT_EQ(Pixel(image, 4, 4), (std::array<int, 4>{255, 128, 0, 255})) << "the first draw's triangle";
        device.DestroyVertexInput(input);
        device.DestroyBuffer(buffer);
        return image;
    });
}

TEST_F(WgpuDeviceParityTest, BlitsMirrorAndScale)
{
    struct Case {
        const char* name;
        Device::Rect source;
        Device::Rect destination;
        Device::FilterMode filter;
    };
    const std::vector<Case> cases{
        {"copy", {0, 0, kWidth, kHeight}, {0, 0, kWidth, kHeight}, Device::FilterMode::Nearest},
        {"part", {8, 4, 32, 16}, {40, 30, 32, 16}, Device::FilterMode::Nearest},
        {"upside down", {0, 0, kWidth, kHeight}, {0, kHeight, kWidth, -kHeight}, Device::FilterMode::Nearest},
        {"mirrored", {0, 0, kWidth, kHeight}, {kWidth, 0, -kWidth, kHeight}, Device::FilterMode::Nearest},
        {"larger", {0, 0, 24, 16}, {0, 0, kWidth, kHeight}, Device::FilterMode::Nearest},
        {"half", {0, 0, kWidth, kHeight}, {10, 10, kWidth / 2, kHeight / 2}, Device::FilterMode::Linear},
        {"larger, filtered", {0, 0, kWidth / 2, kHeight / 2}, {0, 0, kWidth, kHeight}, Device::FilterMode::Linear},
    };
    for (const auto& [name, source, destination, filter] : cases)
    {
        SCOPED_TRACE(name);
        ExpectSame([&, source = source, destination = destination, filter = filter](Device::IRenderDevice& device) {
            const auto pixels = Gradient(kWidth, kHeight);
            Device::TextureDesc desc;
            desc.width = kWidth;
            desc.height = kHeight;
            desc.format = Device::TextureFormat::RGBA8;
            const auto texture = device.CreateTexture(desc, pixels.data());
            Device::RenderTargetDesc targetDesc;
            targetDesc.color.at(0) = texture;
            const auto from = device.CreateRenderTarget(targetDesc);
            TestTarget target(kWidth, kHeight);
            target.Clear({0.0f, 0.0f, 1.0f, 1.0f});
            device.Commands().Blit(from, Device::AttachmentPoint::Color0, source, target.Handle(), destination, filter);
            const auto image = target.Read();
            device.DestroyRenderTarget(from);
            device.DestroyTexture(texture);
            return image;
        },
                   filter == Device::FilterMode::Linear ? 1 : 0);
    }
}

TEST_F(WgpuDeviceParityTest, EveryUploadFormatReadsTheSame)
{
    using Device::TextureFormat;
    for (const auto format : {TextureFormat::RGB, TextureFormat::RGBA, TextureFormat::RGB8, TextureFormat::RGBA8, TextureFormat::RGBA16F})
    {
        SCOPED_TRACE(static_cast<int>(format));
        ExpectSame([format](Device::IRenderDevice& device) {
            // Rows of a multiple of four bytes, which is what GL expects (GL_UNPACK_ALIGNMENT).
            constexpr int width = 36;
            constexpr int height = 5;
            const size_t channels = format == TextureFormat::RGB || format == TextureFormat::RGB8 ? 3 : 4;
            std::vector<uint8_t> bytes(static_cast<size_t>(width) * height * channels);
            for (size_t i = 0; i < bytes.size(); i++)
            {
                bytes[i] = static_cast<uint8_t>(i * 37);
            }
            std::vector<uint16_t> halves(bytes.size());
            for (size_t i = 0; i < halves.size(); i++)
            {
                halves[i] = static_cast<uint16_t>(0x3000 + (i * 61) % 0x0C00); // 0.125 to 1.0.
            }
            Device::TextureDesc desc;
            desc.width = width;
            desc.height = height;
            desc.format = format;
            const auto texture = device.CreateTexture(desc, format == TextureFormat::RGBA16F ? static_cast<const void*>(halves.data()) : bytes.data());
            Device::RenderTargetDesc targetDesc;
            targetDesc.color.at(0) = texture;
            const auto from = device.CreateRenderTarget(targetDesc);
            TestTarget target(kWidth, kHeight);
            target.Clear({0.0f, 0.0f, 1.0f, 0.0f});
            device.Commands().Blit(from, Device::AttachmentPoint::Color0, {0, 0, width, height}, target.Handle(), {0, 0, width, height}, Device::FilterMode::Nearest);
            const auto image = target.Read();
            device.DestroyRenderTarget(from);
            device.DestroyTexture(texture);
            return image;
        });
    }
}

// Dots two pixels large: WebGPU's points are always one, so the device draws squares.
TEST_F(WgpuDeviceParityTest, ThickDotsAreTheSameSize)
{
#ifndef USE_GLES
    GTEST_SKIP() << "Desktop GL ignores gl_PointSize without GL_PROGRAM_POINT_SIZE, which the GL device does not enable.";
#endif
    const auto draw = [](projectm_handle instance, const TestTarget& target) {
        projectm_set_window_size(instance, kWidth, kHeight);
        projectm_load_preset_data(instance,
                                  "[preset00]\nfDecay=0\nfWaveAlpha=0\nwavecode_0_enabled=1\nwavecode_0_samples=50\n"
                                  "wavecode_0_bUseDots=1\nwavecode_0_bDrawThick=1\n"
                                  "wave_0_per_point1=x=0.1+0.8*sample; y=0.2+0.6*sample*sample; r=1; g=sample; b=0; a=1;\n",
                                  false);
        for (const double time : {0.0, 0.1})
        {
            projectm_set_frame_time(instance, time);
            projectm_opengl_render_frame_fbo(instance, target.Id());
        }
        const auto image = target.Read();
        projectm_destroy(instance);
        return image;
    };
    Image gl;
    Image wgpu;
    {
        Device::ScopedDevice current(*m_gl);
        const TestTarget target(kWidth, kHeight);
        gl = draw(projectm_create_seeded(1), target);
    }
    {
        Device::ScopedDevice current(*m_wgpu);
        const TestTarget target(kWidth, kHeight);
        wgpu = draw(TestDevice::CreateWebGpuInstance(m_context, 1), target);
    }
    int lit = 0;
    for (size_t i = 0; i < gl.size(); i += 4)
    {
        lit += gl[i] == 255 ? 1 : 0;
    }
    EXPECT_GT(lit, 150) << "50 dots of four pixels, a few of which overlap";
    EXPECT_LE(MaxDifference(gl, wgpu), 1);
}

TEST_F(WgpuDeviceParityTest, TransitionsLookTheSame)
{
    // These turn 31-bit random numbers into a position, scale or angle with mod(x * 0.001, 0.6): so
    // far from zero a float's steps are as large as the result, which then depends on how a compiler
    // rounds. Burn's noise and the generated mask of the Masked mode hash with fract(sin(x) * 43758.5),
    // which does the same. Any of the results is a good one, so these are left out: every shader that
    // is compared here shows that the uniforms, textures and passes they share are right.
    const std::set<std::string> sensitive{"Burn", "Circle", "Glitch", "MotionBlur", "Sweep", "Warp", "WaterDrop", "ZoomBlur"};
    constexpr auto lastPlainMode = static_cast<int>(TransitionBlendMode::Screen);

    const auto draw = [&](Device::IRenderDevice& device, double progress) {
        Device::ScopedDevice current(device);
        libprojectM::RandomSeed::SetDeterministicSeed(1);
        TransitionShaderManager shaders;
        libprojectM::Renderer::TextureManager textures(std::vector<std::string>{});
        const GradientPreset oldPreset(1.0f);
        const GradientPreset newPreset(2.0f);
        const TestTarget target(kWidth, kHeight);
        libprojectM::Renderer::RenderContext context;
        context.viewportSizeX = kWidth;
        context.viewportSizeY = kHeight;
        context.aspectX = 1.0f;
        context.aspectY = static_cast<float>(kHeight) / static_cast<float>(kWidth);
        context.invAspectX = 1.0f / context.aspectX;
        context.invAspectY = 1.0f / context.aspectY;
        context.textureManager = &textures;
        EXPECT_EQ(shaders.CompiledShaderCount(), 24U) << "a transition does not compile";
        std::map<std::string, Image> images;
        for (size_t index = 0; index < shaders.CompiledShaderCount(); index++)
        {
            if (sensitive.count(shaders.NameAt(index)) != 0)
            {
                continue;
            }
            for (int mode = 0; mode <= lastPlainMode; mode++)
            {
                PresetTransition transition(shaders.CompiledShaderAt(index), 2.0, 0.0);
                transition.SetPassCount(shaders.PassCountAt(index));
                transition.SetBlendMode(static_cast<TransitionBlendMode>(mode));
                auto& commands = device.Commands();
                commands.BeginRenderPass(TargetPass(target, Device::LoadOp::Clear));
                transition.Draw(oldPreset, newPreset, context, {}, progress * 2.0);
                commands.EndRenderPass();
                images[shaders.NameAt(index) + " " + std::to_string(mode)] = target.Read();
            }
        }
        libprojectM::RandomSeed::ClearDeterministicSeed();
        return images;
    };

    for (const double progress : {0.0, 0.4, 1.0})
    {
        const auto gl = draw(*m_gl, progress);
        const auto wgpu = draw(*m_wgpu, progress);
        ASSERT_EQ(gl.size(), wgpu.size());
        ASSERT_FALSE(gl.empty());
        for (const auto& [name, image] : gl)
        {
            EXPECT_LE(MaxDifference(image, wgpu.at(name)), 2) << name << " at " << progress;
        }
    }
}

TEST_F(WgpuDeviceTest, PresentTurnsTheImageUpright)
{
    Device::ScopedDevice current(*m_wgpu);
    TestTarget target(kWidth, kHeight);
    target.Clear({1.0f, 0.0f, 0.0f, 1.0f});
    target.Clear({0.0f, 1.0f, 0.0f, 1.0f}, Device::Rect{0, 0, kWidth, 8}); // The bottom rows.

    // A swap chain's usual format.
    wgpu::TextureDescriptor surfaceDesc;
    surfaceDesc.size = {kWidth, kHeight, 1};
    surfaceDesc.format = wgpu::TextureFormat::BGRA8Unorm;
    surfaceDesc.usage = wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::TextureBinding | wgpu::TextureUsage::CopySrc | wgpu::TextureUsage::CopyDst;
    const auto surface = m_context->Device().CreateTexture(&surfaceDesc);
    auto* const source = m_context->Texture(target.Texture());
    ASSERT_NE(source, nullptr);
    ASSERT_TRUE(m_context->Present(*source, surface.Get()));

    // Row 0 of the surface is its top one, so there the bottom rows are the last ones.
    const auto imported = m_context->ImportTexture(surface.Get());
    ASSERT_TRUE(imported.Valid());
    Device::RenderTargetDesc desc;
    desc.color.at(0) = imported;
    const auto importedTarget = m_wgpu->CreateRenderTarget(desc);
    Image image(static_cast<size_t>(kWidth) * kHeight * 4);
    m_wgpu->Commands().ReadPixels(importedTarget, Device::AttachmentPoint::Color0, {0, 0, kWidth, kHeight}, image.data());
    EXPECT_EQ(Pixel(image, 5, 0), (std::array<int, 4>{255, 0, 0, 255}));
    EXPECT_EQ(Pixel(image, 5, kHeight - 9), (std::array<int, 4>{255, 0, 0, 255}));
    EXPECT_EQ(Pixel(image, 5, kHeight - 8), (std::array<int, 4>{0, 255, 0, 255}));
    EXPECT_EQ(Pixel(image, 5, kHeight - 1), (std::array<int, 4>{0, 255, 0, 255}));
    m_wgpu->DestroyRenderTarget(importedTarget);
    m_wgpu->DestroyTexture(imported);
}

namespace {

auto SrgbDecode(double encoded) -> double
{
    return encoded <= 0.04045 ? encoded / 12.92 : std::pow((encoded + 0.055) / 1.055, 2.4);
}

/// The transfer function of sRGB and Display P3, which an extended-range canvas continues above 1.
auto SrgbEncode(double linear) -> double
{
    return linear <= 0.0031308 ? 12.92 * linear : 1.055 * std::pow(linear, 1.0 / 2.4) - 0.055;
}

} // namespace

/// Presents one colour to a 16-bit float surface and returns what the surface then holds.
class WgpuHdrPresentTest : public WgpuDeviceTest
{
protected:
    auto Present(const std::array<float, 4>& color, const Device::Wgpu::HdrOutput& output) -> std::array<float, 4>
    {
        Device::ScopedDevice current(*m_wgpu);
        Device::TextureDesc desc;
        desc.width = 1;
        desc.height = 1;
        desc.format = Device::TextureFormat::RGBA16F;
        const auto image = m_wgpu->CreateTexture(desc, nullptr);
        const auto target = m_wgpu->CreateRenderTarget(Device::RenderTargetDesc::Color(image));
        Device::RenderPassDesc pass{target, Device::Rect{0, 0, 1, 1}};
        pass.load = Device::LoadOp::Clear;
        pass.clearColor = color;
        m_wgpu->Commands().BeginRenderPass(pass);
        m_wgpu->Commands().EndRenderPass();

        wgpu::TextureDescriptor surfaceDesc;
        surfaceDesc.size = {1, 1, 1};
        surfaceDesc.format = wgpu::TextureFormat::RGBA16Float;
        surfaceDesc.usage = wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::CopySrc;
        const auto surface = m_context->Device().CreateTexture(&surfaceDesc);
        EXPECT_TRUE(m_context->Present(*m_context->Texture(image), surface.Get(), output));
        m_wgpu->DestroyRenderTarget(target);
        m_wgpu->DestroyTexture(image);
        return ReadHalfFloats(surface);
    }

    /// The device's own readback gives 8 bits, clamped.
    auto ReadHalfFloats(const wgpu::Texture& surface) -> std::array<float, 4>
    {
        const auto device = m_context->Device();
        wgpu::BufferDescriptor bufferDesc;
        bufferDesc.size = 256;
        bufferDesc.usage = wgpu::BufferUsage::MapRead | wgpu::BufferUsage::CopyDst;
        const auto buffer = device.CreateBuffer(&bufferDesc);
        wgpu::TexelCopyTextureInfo from;
        from.texture = surface;
        wgpu::TexelCopyBufferInfo to;
        to.buffer = buffer;
        to.layout.bytesPerRow = 256;
        const wgpu::Extent3D size{1, 1, 1};
        const auto encoder = device.CreateCommandEncoder();
        encoder.CopyTextureToBuffer(&from, &to, &size);
        const auto commands = encoder.Finish();
        device.GetQueue().Submit(1, &commands);

        bool done = false;
        buffer.MapAsync(wgpu::MapMode::Read, 0, 256, wgpu::CallbackMode::AllowProcessEvents,
                        [&done](wgpu::MapAsyncStatus, wgpu::StringView) { done = true; });
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
        while (!done && std::chrono::steady_clock::now() < deadline)
        {
            m_context->Poll();
        }
        std::array<float, 4> result{};
        const auto* const halves = static_cast<const uint16_t*>(buffer.GetConstMappedRange(0, 8));
        if (halves == nullptr)
        {
            ADD_FAILURE() << "the surface could not be read";
            return result;
        }
        std::transform(halves, halves + 4, result.begin(), [](uint16_t half) { return glm::unpackHalf1x16(half); });
        return result;
    }
};

TEST_F(WgpuHdrPresentTest, WithoutAPeakThePictureStays)
{
    for (const float value : {0.0f, 0.02f, 0.25f, 0.5f, 0.75f, 1.0f})
    {
        const auto out = Present({value, value * 0.5f, 1.0f - value, 0.3f}, {});
        EXPECT_NEAR(out[0], value, 0.002f);
        EXPECT_NEAR(out[1], value * 0.5f, 0.002f);
        EXPECT_NEAR(out[2], 1.0f - value, 0.002f);
        EXPECT_EQ(out[3], 1.0f) << "an opaque surface";
    }
}

TEST_F(WgpuHdrPresentTest, OnlyHighlightsRiseUpToThePeak)
{
    const auto present = [this](float value) { return Present({value, value, value, 1.0f}, {2.0f, false, false})[1]; };
    EXPECT_NEAR(present(0.0f), 0.0f, 0.001f);
    EXPECT_NEAR(present(0.3f), 0.3f, 0.002f);
    EXPECT_NEAR(present(0.53f), 0.53f, 0.002f) << "below the knee";
    EXPECT_NEAR(present(1.0f), SrgbEncode(2.0), 0.002f) << "white is twice as bright in linear light";
    EXPECT_NEAR(present(1.7f), SrgbEncode(2.0), 0.002f) << "and nothing gets past it";

    float previous = 0.0f;
    for (int step = 0; step <= 32; step++)
    {
        const float value = present(static_cast<float>(step) / 32.0f);
        EXPECT_GE(value, static_cast<float>(step) / 32.0f - 0.002f);
        EXPECT_GE(value, previous) << "the curve turns back at " << step;
        previous = value;
    }
}

TEST_F(WgpuHdrPresentTest, HighlightsKeepTheirHue)
{
    const std::array<float, 4> color{0.95f, 0.6f, 0.2f, 1.0f};
    const auto out = Present(color, {3.0f, false, false});
    const double gain = SrgbDecode(out[0]) / SrgbDecode(color[0]);
    EXPECT_GT(gain, 2.0);
    EXPECT_NEAR(SrgbDecode(out[1]) / SrgbDecode(color[1]), gain, 0.03);
    EXPECT_NEAR(SrgbDecode(out[2]) / SrgbDecode(color[2]), gain, 0.03);
}

TEST_F(WgpuHdrPresentTest, DisplayP3ShowsTheSameColours)
{
    // The matrix has to act on linear light: applied to encoded values it shifts hue.
    const auto red = Present({1.0f, 0.0f, 0.0f, 1.0f}, {1.0f, true, false});
    EXPECT_NEAR(red[0], 0.9175f, 0.002f);
    EXPECT_NEAR(red[1], 0.2003f, 0.002f);
    EXPECT_NEAR(red[2], 0.1386f, 0.002f);

    constexpr std::array<std::array<double, 3>, 3> matrix{{{0.8224621, 0.1775380, 0.0}, {0.0331941, 0.9668058, 0.0}, {0.0170827, 0.0723974, 0.9105199}}};
    for (const auto& color : std::vector<std::array<float, 4>>{{0.0f, 1.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 1.0f, 1.0f}, {1.0f, 1.0f, 1.0f, 1.0f}, {0.4f, 0.7f, 0.2f, 1.0f}})
    {
        const auto out = Present(color, {1.0f, true, false});
        for (size_t row = 0; row < matrix.size(); row++)
        {
            double linear = 0.0;
            for (size_t column = 0; column < 3; column++)
            {
                linear += matrix.at(row).at(column) * SrgbDecode(color.at(column));
            }
            EXPECT_NEAR(out.at(row), SrgbEncode(linear), 0.003) << row;
        }
    }
}

TEST_F(WgpuHdrPresentTest, TransparentSurfacesStayPremultiplied)
{
    // Half transparent white is as bright as white behind half of the page.
    const auto out = Present({0.5f, 0.5f, 0.5f, 0.5f}, {2.0f, false, true});
    EXPECT_NEAR(out[3], 0.5f, 0.001f);
    EXPECT_NEAR(out[0], SrgbEncode(2.0) * 0.5, 0.002f);
    const auto clear = Present({0.0f, 0.0f, 0.0f, 0.0f}, {2.0f, false, true});
    EXPECT_EQ(clear, (std::array<float, 4>{}));
}

TEST_F(WgpuDeviceTest, ReportsWgslThatDoesNotCompile)
{
    const auto program = m_wgpu->CreateProgram();
    Device::ShaderModuleDesc module;
    module.sources.push_back({Device::ShaderLanguage::Wgsl,
                              "@vertex fn vs_main() -> @builtin(position) vec4f { return vec4f(0.0); }",
                              "@fragment fn fs_main() -> @location(0) vec4f { return undeclared; }"});
    const auto result = m_wgpu->FinishCompileProgram(program, m_wgpu->BeginCompileProgram(program, module));
    EXPECT_NE(result.status, Device::ProgramCompileResult::Status::Ok);
    EXPECT_NE(result.log.find("undeclared"), std::string::npos) << result.log;
    m_wgpu->DestroyProgram(program);
}

namespace {

class WgpuApiTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        m_context = projectm_webgpu_context_create(nullptr, nullptr);
        if (m_context == nullptr)
        {
            ASSERT_FALSE(TestDevice::IsWebGpu()) << "PROJECTM_TEST_DEVICE=wgpu, but there is no WebGPU adapter";
            GTEST_SKIP() << "no WebGPU adapter";
        }
    }

    void TearDown() override
    {
        projectm_webgpu_context_destroy(m_context);
    }

    auto CreateInstance() -> projectm_handle
    {
        auto* const instance = projectm_create_webgpu_seeded(m_context, 1);
        EXPECT_NE(instance, nullptr);
        projectm_set_window_size(instance, kWidth, kHeight);
        projectm_load_preset_file(instance, PROJECTM_PRESET_TESTS_DIR "/100-square.milk", false);
        return instance;
    }

    projectm_webgpu_context_handle m_context{nullptr};
};

} // namespace

TEST_F(WgpuApiTest, RendersIntoATarget)
{
    const auto target = projectm_webgpu_target_create(m_context, kWidth, kHeight);
    ASSERT_NE(target, 0U);
    auto* const instance = CreateInstance();
    for (int frame = 0; frame < 3; frame++)
    {
        projectm_opengl_render_frame_fbo(instance, target);
    }
    Image image(static_cast<size_t>(kWidth) * kHeight * 4);
    EXPECT_FALSE(projectm_webgpu_target_read(m_context, target, image.data(), image.size() - 1)) << "too small";
    ASSERT_TRUE(projectm_webgpu_target_read(m_context, target, image.data(), image.size()));
    EXPECT_GT(std::set<uint8_t>(image.begin(), image.end()).size(), 2U) << "the frame is empty";

    // Nothing is ever drawn to framebuffer 0: there is no default one.
    projectm_opengl_render_frame(instance);
    projectm_destroy(instance);
    projectm_webgpu_target_destroy(m_context, target);
    EXPECT_FALSE(projectm_webgpu_target_read(m_context, target, image.data(), image.size()));
}

TEST_F(WgpuApiTest, TimesThePassesOfAFrame)
{
    double total = 0.0;
    std::array<double, PROJECTM_PERF_GPU_STAGE_COUNT> stages{};
    EXPECT_EQ(projectm_webgpu_gpu_timing_result(m_context, &total, stages.data(), stages.size()), 0U);
    EXPECT_EQ(total, -1.0) << "no result yet";
    if (!projectm_webgpu_gpu_timing_available(m_context))
    {
        // Without the feature every call is a no-op.
        projectm_webgpu_gpu_timing_begin_frame(m_context);
        projectm_webgpu_gpu_timing_end_frame(m_context);
        EXPECT_EQ(projectm_webgpu_gpu_timing_result(m_context, nullptr, nullptr, 0), 0U);
        GTEST_SKIP() << "the adapter has no timestamp-query feature";
    }

    const auto target = projectm_webgpu_target_create(m_context, kWidth, kHeight);
    ASSERT_NE(target, 0U);
    auto* const instance = CreateInstance();
    // Stages are tracked while timers are on and somebody listens, as the WASM host does.
    projectm_perf_set_enabled(true);
    projectm_perf_set_instance_gpu_stage_callback(
        instance, [](projectm_perf_gpu_stage, void*) {}, nullptr);
    projectm_load_preset_file(instance, PROJECTM_PRESET_TESTS_DIR "/280-compshader-blur3.milk", false);

    Image image(static_cast<size_t>(kWidth) * kHeight * 4);
    uint64_t last = 0;
    for (int frame = 0; frame < 6; frame++)
    {
        projectm_webgpu_gpu_timing_begin_frame(m_context);
        projectm_opengl_render_frame_fbo(instance, target);
        projectm_webgpu_gpu_timing_end_frame(m_context);
        // Reading waits for the GPU, which delivers the timestamps of the frames before.
        ASSERT_TRUE(projectm_webgpu_target_read(m_context, target, image.data(), image.size()));
        const auto result = projectm_webgpu_gpu_timing_result(m_context, &total, stages.data(), stages.size());
        EXPECT_GE(result, last) << "an older result replaced a newer one";
        last = result;
    }
    projectm_perf_set_instance_gpu_stage_callback(instance, nullptr, nullptr);
    projectm_perf_set_enabled(false);

    ASSERT_GT(last, 0U) << "no timestamps came back in six frames";
    EXPECT_LE(last, 6U);
    EXPECT_GE(total, 0.0);
    double sum = 0.0;
    for (const double stage : stages)
    {
        EXPECT_GE(stage, 0.0);
        sum += stage;
    }
    EXPECT_NEAR(sum, total, 1.0e-6) << "the stages are the whole of the frame";
    EXPECT_GT(stages.at(PROJECTM_PERF_GPU_STAGE_WARP) + stages.at(PROJECTM_PERF_GPU_STAGE_BLUR) + stages.at(PROJECTM_PERF_GPU_STAGE_COMPOSITE), 0.0)
        << "every pass was counted as 'other': " << stages.at(PROJECTM_PERF_GPU_STAGE_OTHER) << " ms";

    // Past the end of a short array nothing is written.
    std::array<double, 2> few{-5.0, -5.0};
    projectm_webgpu_gpu_timing_result(m_context, nullptr, few.data(), 1);
    EXPECT_EQ(few[1], -5.0);

    projectm_destroy(instance);
    projectm_webgpu_target_destroy(m_context, target);
}

TEST_F(WgpuApiTest, FloatTargetsHoldTheSamePicture)
{
    std::array<Image, 2> images;
    std::array<uint32_t, 2> targets{projectm_webgpu_target_create(m_context, kWidth, kHeight), projectm_webgpu_target_create_float(m_context, kWidth, kHeight)};
    for (size_t i = 0; i < targets.size(); i++)
    {
        ASSERT_NE(targets.at(i), 0U);
        auto* const instance = CreateInstance();
        projectm_set_frame_time(instance, 1.0); // The same one, whatever the clock says.
        projectm_load_preset_file(instance, PROJECTM_PRESET_TESTS_DIR "/280-compshader-blur3.milk", false);
        projectm_opengl_render_frame_fbo(instance, targets.at(i));
        images.at(i).resize(static_cast<size_t>(kWidth) * kHeight * 4);
        ASSERT_TRUE(projectm_webgpu_target_read(m_context, targets.at(i), images.at(i).data(), images.at(i).size()));
        projectm_destroy(instance);
    }
    EXPECT_LE(MaxDifference(images[0], images[1]), 1);
    EXPECT_EQ(projectm_webgpu_target_create_float(m_context, 0, kHeight), 0U);
    EXPECT_FALSE(projectm_webgpu_present_hdr(m_context, targets[1], nullptr, true, false, 2.0f));
}

TEST_F(WgpuApiTest, ALostDeviceStopsDrawingWithoutHarm)
{
    const auto target = projectm_webgpu_target_create(m_context, kWidth, kHeight);
    auto* const instance = CreateInstance();
    projectm_opengl_render_frame_fbo(instance, target);
    EXPECT_FALSE(projectm_webgpu_context_is_lost(m_context));

    projectm_webgpu_context_notify_lost(m_context);
    EXPECT_TRUE(projectm_webgpu_context_is_lost(m_context));
    projectm_load_preset_file(instance, PROJECTM_PRESET_TESTS_DIR "/280-compshader-blur3.milk", false);
    projectm_opengl_render_frame_fbo(instance, target);
    Image image(static_cast<size_t>(kWidth) * kHeight * 4);
    EXPECT_FALSE(projectm_webgpu_target_read(m_context, target, image.data(), image.size()));
    EXPECT_FALSE(projectm_webgpu_present(m_context, target, nullptr));
    projectm_destroy(instance);

    // The recovery: a new context and new instances.
    projectm_webgpu_context_destroy(m_context);
    m_context = projectm_webgpu_context_create(nullptr, nullptr);
    ASSERT_NE(m_context, nullptr);
    const auto newTarget = projectm_webgpu_target_create(m_context, kWidth, kHeight);
    auto* const newInstance = CreateInstance();
    projectm_opengl_render_frame_fbo(newInstance, newTarget);
    EXPECT_TRUE(projectm_webgpu_target_read(m_context, newTarget, image.data(), image.size()));
    projectm_destroy(newInstance);
}

TEST_F(WgpuApiTest, RefusesHalfAHostDevice)
{
    EXPECT_EQ(projectm_webgpu_context_create(reinterpret_cast<WGPUInstanceImpl*>(1), nullptr), nullptr);
    EXPECT_EQ(projectm_create_webgpu(nullptr), nullptr);
    EXPECT_EQ(projectm_webgpu_target_create(m_context, 0, 10), 0U);
    EXPECT_EQ(projectm_webgpu_target_create(m_context, 100000, 10), 0U);
    EXPECT_EQ(projectm_webgpu_target_import(m_context, nullptr), 0U);
}
