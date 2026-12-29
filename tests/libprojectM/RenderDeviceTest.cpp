/**
 * @file RenderDeviceTest.cpp
 * @brief The render-device seam (Renderer::Device, docs/RENDER_DEVICE.md).
 *
 * Three groups:
 *
 *  - Without GL: ResourceStateTracker on its own (a draw that samples the texture its own
 *    target renders to is a hazard, and so is a blit or copy that reads what it writes;
 *    sampling a different texture, or leaving the target's texture bound on a unit the
 *    program does not read, is not), and PipelineDesc hashing.
 *  - RenderDeviceTest, on GL (SDL2 + a display, or xvfb-run) and on WebGPU (TestDevice.hpp): a
 *    pass that clears a render target reads back the clear colour; pipelines are cached by
 *    description; clears ignore the pipeline's write masks; draws read the uniform ranges, bind
 *    groups and vertex inputs they name; and with validation on a real feedback draw is reported
 *    through the backend's hooks and reaches the projectm_set_log_callback() callback.
 *  - GlDeviceTest, on GL only: pipelines apply their state, skip what is already applied until
 *    IGlInterop::InvalidateState(), and a draw without one is skipped; clears keep the pipeline's
 *    masks; IGlInterop::CaptureState()/RestoreState() round-trip; and what a host finds bound.
 */

#include "TestDevice.hpp"

#include <EngineContext.hpp>

#include <Renderer/Device/RenderDevice.hpp>
#include <Renderer/Device/ResourceStateTracker.hpp>
#include <Renderer/Shader.hpp>
#include <Renderer/ShaderPrelude.hpp>
#include <Renderer/UniformBlocks.hpp>
#include <Renderer/UniformRingBuffer.hpp>

#include "TestGl.hpp"

#include <gtest/gtest.h>

#include <projectM-4/logging.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace Device = libprojectM::Renderer::Device;

namespace {

constexpr int kWidth = 16;
constexpr int kHeight = 8;

constexpr int kSamplerLocation = 3;

/** @brief A tracker with one program that samples kSamplerLocation, set to @a unit. */
auto TrackerWithSamplingProgram(int unit) -> Device::ResourceStateTracker
{
    Device::ResourceStateTracker tracker;
    tracker.SetEnabled(true);
    tracker.OnProgramLinked({1}, {kSamplerLocation});
    tracker.OnSetProgram({1});
    tracker.OnSetUniformInt(kSamplerLocation, 1, &unit);
    return tracker;
}

} // namespace

TEST(ResourceStateTrackerTest, DisabledByDefaultAndRecordsNothing)
{
    Device::ResourceStateTracker tracker;
    EXPECT_FALSE(tracker.Enabled());

    tracker.OnSetAttachments({7}, Device::RenderTargetDesc::Color({3}));
    tracker.OnBindRenderTarget(Device::TargetBinding::Draw, {7});
    tracker.OnBindTexture(0, Device::TextureTarget::Texture2D, {3});
    tracker.OnDraw();

    EXPECT_EQ(tracker.HazardCount(), 0u);
    EXPECT_EQ(tracker.StateOf({3}), Device::ResourceState::Undefined);
}

TEST(ResourceStateTrackerTest, SamplingTheTargetTextureIsAHazard)
{
    auto tracker = TrackerWithSamplingProgram(0);
    tracker.OnSetAttachments({7}, Device::RenderTargetDesc::Color({3}));
    tracker.OnBindRenderTarget(Device::TargetBinding::Draw, {7});
    tracker.OnBindTexture(0, Device::TextureTarget::Texture2D, {3});

    tracker.OnDraw();
    tracker.OnDraw();

    EXPECT_EQ(tracker.HazardCount(), 2u);
    ASSERT_EQ(tracker.HazardMessages().size(), 1u) << "the same hazard is described once";
    EXPECT_NE(tracker.HazardMessages().front().find("texture 3"), std::string::npos);
    EXPECT_NE(tracker.HazardMessages().front().find("render target 7"), std::string::npos);
}

TEST(ResourceStateTrackerTest, UnreadUnitIsNotAHazard)
{
    // The program reads unit 0; the target's own texture sits on unit 1, which nothing samples.
    auto tracker = TrackerWithSamplingProgram(0);
    tracker.OnSetAttachments({7}, Device::RenderTargetDesc::Color({3}));
    tracker.OnBindRenderTarget(Device::TargetBinding::Draw, {7});
    tracker.OnBindTexture(0, Device::TextureTarget::Texture2D, {4});
    tracker.OnBindTexture(1, Device::TextureTarget::Texture2D, {3});

    tracker.OnDraw();

    EXPECT_EQ(tracker.HazardCount(), 0u);
    EXPECT_EQ(tracker.StateOf({4}), Device::ResourceState::ShaderResource);
    EXPECT_EQ(tracker.StateOf({3}), Device::ResourceState::RenderTarget);
}

TEST(ResourceStateTrackerTest, SamplerUnitFollowsUniformAssignment)
{
    // Same bindings as above, but the sampler is pointed at unit 1.
    auto tracker = TrackerWithSamplingProgram(1);
    tracker.OnSetAttachments({7}, Device::RenderTargetDesc::Color({3}));
    tracker.OnBindRenderTarget(Device::TargetBinding::Draw, {7});
    tracker.OnBindTexture(0, Device::TextureTarget::Texture2D, {4});
    tracker.OnBindTexture(1, Device::TextureTarget::Texture2D, {3});

    tracker.OnDraw();

    EXPECT_EQ(tracker.HazardCount(), 1u);
}

TEST(ResourceStateTrackerTest, DetachingEndsTheHazard)
{
    auto tracker = TrackerWithSamplingProgram(0);
    tracker.OnSetAttachments({7}, Device::RenderTargetDesc::Color({3}));
    tracker.OnBindRenderTarget(Device::TargetBinding::Draw, {7});
    tracker.OnBindTexture(0, Device::TextureTarget::Texture2D, {3});
    tracker.OnSetAttachments({7}, {});

    tracker.OnDraw();

    EXPECT_EQ(tracker.HazardCount(), 0u);
}

TEST(ResourceStateTrackerTest, BlitAndCopyThatReadWhatTheyWrite)
{
    Device::ResourceStateTracker tracker;
    tracker.SetEnabled(true);

    // Blit from target 7 into target 8, both backed by texture 3.
    tracker.OnSetAttachments({7}, Device::RenderTargetDesc::Color({3}));
    tracker.OnSetAttachments({8}, Device::RenderTargetDesc::Color({3}));
    tracker.OnBlit({7}, {8});
    EXPECT_EQ(tracker.HazardCount(), 1u);

    // Copy from target 7 into texture 3.
    tracker.ResetHazards();
    tracker.OnCopyToTexture({7}, {3});
    EXPECT_EQ(tracker.HazardCount(), 1u);

    // Copying into a different texture is fine.
    tracker.ResetHazards();
    tracker.OnCopyToTexture({7}, {5});
    EXPECT_EQ(tracker.HazardCount(), 0u);
    EXPECT_EQ(tracker.StateOf({3}), Device::ResourceState::CopySource);
    EXPECT_EQ(tracker.StateOf({5}), Device::ResourceState::CopyDestination);
}

TEST(ResourceStateTrackerTest, DestroyedTextureIsForgotten)
{
    auto tracker = TrackerWithSamplingProgram(0);
    tracker.OnSetAttachments({7}, Device::RenderTargetDesc::Color({3}));
    tracker.OnBindRenderTarget(Device::TargetBinding::Draw, {7});
    tracker.OnBindTexture(0, Device::TextureTarget::Texture2D, {3});
    tracker.OnDestroyTexture({3});

    // GL reuses names: a new texture 3 is neither attached nor bound.
    tracker.OnDraw();

    EXPECT_EQ(tracker.HazardCount(), 0u);
    EXPECT_EQ(tracker.StateOf({3}), Device::ResourceState::Undefined);
}

namespace {

TEST(ResourceStateTrackerTest, PassViolations)
{
    auto tracker = TrackerWithSamplingProgram(0);
    const Device::RenderTargetHandle target{7};
    const Device::RenderTargetHandle other{8};
    Device::RenderPassDesc pass;
    pass.target = target;
    pass.label = "test pass";

    // Draws and clears belong in a pass.
    tracker.OnDraw();
    tracker.OnClear();
    EXPECT_EQ(tracker.PassViolationCount(), 2u);

    tracker.ResetPassViolations();
    tracker.OnBindRenderTarget(Device::TargetBinding::Draw, target);
    tracker.OnBeginRenderPass(pass);
    tracker.OnDraw();
    tracker.OnClear();
    tracker.OnBindRenderTarget(Device::TargetBinding::Read, other);                         // Read sources may change,
    tracker.OnSetAttachments(other, Device::RenderTargetDesc{}.SetAttachment(Device::AttachmentPoint::Color1, {3})); // and other targets.
    EXPECT_EQ(tracker.PassViolationCount(), 0u);
    EXPECT_EQ(tracker.PassCount(), 1u);

    // Copies, blits and readbacks do not; nor does changing the target or its attachments.
    tracker.OnBlit(other, target);
    tracker.OnCopyToTexture(other, {3});
    tracker.OnReadPixels(other);
    tracker.OnSetAttachments(target, Device::RenderTargetDesc{}.SetAttachment(Device::AttachmentPoint::Color1, {3}));
    tracker.OnBindRenderTarget(Device::TargetBinding::Draw, other);
    EXPECT_EQ(tracker.PassViolationCount(), 5u);
    ASSERT_EQ(tracker.PassViolationMessages().size(), 5u);
    EXPECT_NE(tracker.PassViolationMessages().back().find("test pass"), std::string::npos);
    tracker.OnEndRenderPass();

    // After the pass, all of that is fine again.
    tracker.ResetPassViolations();
    tracker.OnBlit(other, target);
    tracker.OnSetAttachments(target, Device::RenderTargetDesc{}.SetAttachment(Device::AttachmentPoint::Color1, {3}));
    EXPECT_EQ(tracker.PassViolationCount(), 0u);
}

TEST(ResourceStateTrackerTest, PassViolationsNeedValidation)
{
    Device::ResourceStateTracker tracker;
    tracker.OnDraw();
    tracker.OnPassViolation("ignored");
    EXPECT_EQ(tracker.PassViolationCount(), 0u);
}

TEST(PipelineDescTest, EqualDescriptionsHashEqual)
{
    Device::PipelineDesc first;
    first.shader = Device::ProgramHandle{7};
    first.vertexLayout.AddBuffer(0, 2, 8).AddBuffer(2, 2, 8);
    first.WithBlend(Device::BlendState::Alpha());

    auto second = first;
    EXPECT_EQ(first, second);
    EXPECT_EQ(Device::Hash(first), Device::Hash(second));

    // Each part of the description takes part in the key.
    second.WithBlend(Device::BlendState::AdditiveAlpha());
    EXPECT_NE(first, second);
    EXPECT_NE(Device::Hash(first), Device::Hash(second));

    second = first;
    second.raster.lineSmooth = true;
    EXPECT_NE(Device::Hash(first), Device::Hash(second));

    second = first;
    second.topology = Device::PrimitiveType::LineStrip;
    EXPECT_NE(Device::Hash(first), Device::Hash(second));

    second = first;
    second.vertexLayout.AddBuffer(1, 4, 16);
    EXPECT_NE(Device::Hash(first), Device::Hash(second));

    second = first;
    second.depthStencil.depthWrite = false;
    EXPECT_NE(Device::Hash(first), Device::Hash(second));
}

#ifdef USE_GLES
constexpr const char* kShaderHeader = "#version 300 es\nprecision mediump float;\n";
#else
constexpr const char* kShaderHeader = "#version 330 core\n";
#endif

/// A module in GLSL (without its header) and WGSL: the device takes its own.
auto Module(const std::string& vertexGlsl, const std::string& fragmentGlsl, const std::string& vertexWgsl, const std::string& fragmentWgsl,
            Device::BindGroupLayoutDesc layout = {}) -> Device::ShaderModuleDesc
{
    Device::ShaderModuleDesc module;
    module.sources.push_back({libprojectM::Renderer::kShaderLanguage, kShaderHeader + vertexGlsl, kShaderHeader + fragmentGlsl});
    module.sources.push_back({Device::ShaderLanguage::Wgsl, vertexWgsl, fragmentWgsl});
    module.layout = std::move(layout);
    return module;
}

void CollectLog(const char* message, projectm_log_level /*level*/, void* userData)
{
    static_cast<std::vector<std::string>*>(userData)->emplace_back(message);
}

// A fullscreen triangle from gl_VertexID, no vertex buffers.
constexpr const char* kVertexBody = R"(
void main()
{
    vec2 position = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    gl_Position = vec4(position * 2.0 - 1.0, 0.0, 1.0);
}
)";

constexpr const char* kVertexWgsl = R"(
@vertex fn vs_main(@builtin(vertex_index) index: u32) -> @builtin(position) vec4f
{
    let position = vec2f(f32((index << 1u) & 2u), f32(index & 2u));
    return vec4f(position * 2.0 - 1.0, 0.0, 1.0);
}
)";

constexpr const char* kFragmentBody = R"(
uniform sampler2D source;
out vec4 color;
void main()
{
    color = texture(source, vec2(0.5));
}
)";

constexpr const char* kFragmentWgsl = R"(
@group(1) @binding(0) var source_tex: texture_2d<f32>;
@group(1) @binding(1) var source_smp: sampler;
@fragment fn fs_main() -> @location(0) vec4f
{
    return textureSample(source_tex, source_smp, vec2f(0.5));
}
)";

auto SamplingModule() -> Device::ShaderModuleDesc
{
    return Module(kVertexBody, kFragmentBody, kVertexWgsl, kFragmentWgsl, Device::BindGroupLayoutDesc{}.AddTexture("source", 0));
}

} // namespace

class RenderDeviceTest : public testing::Test
{
protected:
    // One context for the suite, for the reason PerPixelGpuRenderTest gives.
    static void SetUpTestSuite()
    {
        s_testDevice = libprojectM::Test::TestDevice::Create();
    }

    static void TearDownTestSuite()
    {
        s_testDevice.reset();
    }

    void SetUp() override
    {
        if (s_testDevice == nullptr || !s_testDevice->MakeCurrent())
        {
            GTEST_SKIP() << "No render device available (GL needs SDL2 and a display, or xvfb-run).";
        }
        // A device of the test's own, so turning validation on cannot leak into other tests.
        m_device = s_testDevice->CreateDevice();
        m_scope = std::make_unique<Device::ScopedDevice>(*m_device);
    }

    void TearDown() override
    {
        m_scope.reset();
        m_device.reset();
    }

    /** @brief An RGBA8 texture of kWidth x kHeight, nearest-filtered and edge-clamped. */
    auto CreateColorTexture() -> Device::TextureHandle
    {
        Device::TextureDesc desc;
        desc.width = kWidth;
        desc.height = kHeight;
        desc.format = Device::TextureFormat::RGBA8;
        desc.sampling = Device::TextureSampling{Device::FilterMode::Nearest, Device::WrapMode::ClampToEdge};
        return m_device->CreateTexture(desc, nullptr);
    }

    /** @brief A render target with @a texture on colour attachment 0. */
    auto CreateTarget(Device::TextureHandle texture) -> Device::RenderTargetHandle
    {
        const auto target = m_device->CreateRenderTarget(Device::RenderTargetDesc::Color(texture));
        EXPECT_TRUE(m_device->ValidateRenderTarget(target).complete);
        return target;
    }

    /** @brief A pass over all of @a target that clears it to @a color. */
    static auto ClearPass(Device::RenderTargetHandle target, const std::array<float, 4>& color) -> Device::RenderPassDesc
    {
        Device::RenderPassDesc pass;
        pass.target = target;
        pass.viewport = Device::Rect{0, 0, kWidth, kHeight};
        pass.load = Device::LoadOp::Clear;
        pass.clearColor = color;
        return pass;
    }

    auto ReadTarget(Device::RenderTargetHandle target) -> std::vector<uint8_t>
    {
        auto& commands = m_device->Commands();
        std::vector<uint8_t> pixels(static_cast<size_t>(kWidth) * kHeight * 4);
        commands.ReadPixels(target, Device::AttachmentPoint::Color0, {0, 0, kWidth, kHeight}, pixels.data());
        return pixels;
    }

    /** @brief Ends the frame: nothing stays bound, and on GL the defaults are back. */
    static void EndFrame()
    {
        {
            const Device::ScopedPipelineReset reset;
        }
        Device::HandBackRenderTarget(Device::Current(), {});
    }

    /** @brief GL errors, or WebGPU validation errors, since the last call. */
    static auto Errors() -> uint32_t
    {
        return s_testDevice->TakeErrors();
    }

    static std::unique_ptr<libprojectM::Test::TestDevice> s_testDevice;

    std::unique_ptr<Device::IRenderDevice> m_device;
    std::unique_ptr<Device::ScopedDevice> m_scope;
};

std::unique_ptr<libprojectM::Test::TestDevice> RenderDeviceTest::s_testDevice;

/** @brief What only GL has: state to capture, and what a host finds bound. */
class GlDeviceTest : public RenderDeviceTest
{
protected:
    void SetUp() override
    {
        if (libprojectM::Test::TestDevice::IsWebGpu())
        {
            GTEST_SKIP() << "GL only";
        }
        RenderDeviceTest::SetUp();
    }
};

TEST_F(RenderDeviceTest, CurrentIsTheScopedDevice)
{
    EXPECT_EQ(&Device::Current(), m_device.get());
    EXPECT_EQ(&Device::Commands(), &m_device->Commands());
}

TEST_F(RenderDeviceTest, ClearPassReadsBack)
{
    const auto texture = CreateColorTexture();
    const auto target = CreateTarget(texture);
    auto& commands = m_device->Commands();

    Device::RenderPassDesc pass;
    pass.target = target;
    pass.viewport = Device::Rect{0, 0, kWidth, kHeight};
    pass.load = Device::LoadOp::Clear;
    pass.clearColor = {1.0f, 0.0f, 1.0f, 1.0f};
    commands.BeginRenderPass(pass);
    commands.EndRenderPass();

    const auto pixels = ReadTarget(target);
    for (size_t i = 0; i < pixels.size(); i += 4)
    {
        ASSERT_EQ(pixels[i], 255) << "pixel " << i / 4;
        ASSERT_EQ(pixels[i + 1], 0) << "pixel " << i / 4;
        ASSERT_EQ(pixels[i + 2], 255) << "pixel " << i / 4;
        ASSERT_EQ(pixels[i + 3], 255) << "pixel " << i / 4;
    }

    EndFrame();
    m_device->DestroyRenderTarget(target);
    m_device->DestroyTexture(texture);
    EXPECT_EQ(Errors(), 0u);
}

TEST_F(RenderDeviceTest, PipelinesAreCachedByDescription)
{
    std::vector<Device::PipelineHandle> handles;
    {
        libprojectM::Renderer::Shader shader;
        shader.CompileProgram(SamplingModule());

        Device::PipelineDesc alpha;
        alpha.shader = shader.Handle();
        alpha.WithBlend(Device::BlendState::Alpha());
        auto replace = alpha;
        replace.WithBlend(Device::BlendState::Replace());

        const auto first = m_device->CreatePipeline(alpha);
        ASSERT_TRUE(first.Valid());
        EXPECT_EQ(m_device->CreatePipeline(alpha), first);
        const auto second = m_device->CreatePipeline(replace);
        EXPECT_NE(second, first);
        EXPECT_EQ(m_device->PipelineCount(), 2u);
        ASSERT_NE(m_device->Pipeline(first), nullptr);
        EXPECT_EQ(*m_device->Pipeline(first), alpha);

        // A pipeline needs a program.
        EXPECT_FALSE(m_device->CreatePipeline(Device::PipelineDesc{}).Valid());
        handles = {first, second};
    }

    // Deleting the program drops its pipelines.
    EXPECT_EQ(m_device->PipelineCount(), 0u);
    for (const auto handle : handles)
    {
        EXPECT_EQ(m_device->Pipeline(handle), nullptr);
    }
    EXPECT_EQ(Errors(), 0u);
}

TEST_F(GlDeviceTest, PipelineAppliesItsStateOnce)
{
    libprojectM::Renderer::Shader shader;
    shader.CompileProgram(std::string(kShaderHeader) + kVertexBody, std::string(kShaderHeader) + kFragmentBody);
    const auto isEnabled = [](GLenum capability) { return glIsEnabled(capability) == GL_TRUE; };
    const auto integer = [](GLenum name) {
        GLint value{};
        glGetIntegerv(name, &value);
        return value;
    };

    Device::PipelineDesc desc;
    desc.shader = shader.Handle();
    desc.WithBlend(Device::BlendState::Alpha());
    desc.depthStencil.depthWrite = false;
    Device::SetPipeline(*m_device, desc);
    EXPECT_TRUE(isEnabled(GL_BLEND));
    EXPECT_EQ(integer(GL_BLEND_SRC_RGB), GL_SRC_ALPHA);
    EXPECT_EQ(integer(GL_BLEND_DST_RGB), GL_ONE_MINUS_SRC_ALPHA);
    EXPECT_EQ(integer(GL_DEPTH_WRITEMASK), GL_FALSE);
    EXPECT_EQ(static_cast<uint32_t>(integer(GL_CURRENT_PROGRAM)), shader.Handle().id);

    // The command list skips state it already applied, so GL changed behind its back stays
    // changed until InvalidateState() (ScopedDevice calls it when devices switch).
    glDisable(GL_BLEND);
    Device::SetPipeline(*m_device, desc);
    EXPECT_FALSE(isEnabled(GL_BLEND));
    m_device->GlInterop()->InvalidateState();
    Device::SetPipeline(*m_device, desc);
    EXPECT_TRUE(isEnabled(GL_BLEND));

    // Hosts get GL's defaults back.
    m_device->GlInterop()->ResetPipelineState();
    EXPECT_FALSE(isEnabled(GL_BLEND));
    EXPECT_EQ(integer(GL_DEPTH_WRITEMASK), GL_TRUE);
    EXPECT_EQ(integer(GL_CURRENT_PROGRAM), 0);
    EXPECT_EQ(glGetError(), static_cast<GLenum>(GL_NO_ERROR));
}

TEST_F(GlDeviceTest, BlendOperationIsPipelineAndHostState)
{
    libprojectM::Renderer::Shader shader;
    shader.CompileProgram(std::string(kShaderHeader) + kVertexBody, std::string(kShaderHeader) + kFragmentBody);
    const auto operation = [] {
        GLint value{};
        glGetIntegerv(GL_BLEND_EQUATION_RGB, &value);
        return static_cast<GLenum>(value);
    };

    Device::PipelineDesc minimum;
    minimum.shader = shader.Handle();
    minimum.WithBlend(Device::BlendState::Minimum());
    auto alpha = minimum;
    alpha.WithBlend(Device::BlendState::Alpha());
    auto replace = minimum;
    replace.WithBlend(Device::BlendState::Replace());
    EXPECT_NE(Device::Hash(minimum), Device::Hash(alpha));

    Device::SetPipeline(*m_device, minimum);
    EXPECT_EQ(operation(), static_cast<GLenum>(GL_MIN));
    Device::SetPipeline(*m_device, alpha);
    EXPECT_EQ(operation(), static_cast<GLenum>(GL_FUNC_ADD));

    // A host's own operation survives a frame, and the engine's never reaches the host.
    glBlendEquation(GL_MAX);
    m_device->GlInterop()->InvalidateState();
    Device::SetPipeline(*m_device, minimum);
    m_device->GlInterop()->ResetPipelineState();
    EXPECT_EQ(operation(), static_cast<GLenum>(GL_FUNC_ADD));
    Device::SetPipeline(*m_device, minimum);
    Device::SetPipeline(*m_device, replace);
    m_device->GlInterop()->ResetPipelineState();
    EXPECT_EQ(operation(), static_cast<GLenum>(GL_FUNC_ADD));
    EXPECT_EQ(glGetError(), static_cast<GLenum>(GL_NO_ERROR));
}

TEST_F(GlDeviceTest, DrawNeedsAPipelineAndAVertexInput)
{
    libprojectM::Renderer::Shader shader;
    shader.CompileProgram(std::string(kShaderHeader) + kVertexBody, std::string(kShaderHeader) + kFragmentBody);
    std::vector<std::string> logged;
    projectm_set_log_callback(&CollectLog, true, &logged);
    projectm_set_log_level(PROJECTM_LOG_LEVEL_WARN, true);
    auto& commands = m_device->Commands();
    // A negative count is GL_INVALID_VALUE, so whether the draw reached GL shows in glGetError().
    const auto drawReachesGl = [&commands] {
        commands.Draw(0, -1);
        return glGetError() == GL_INVALID_VALUE;
    };

    m_device->GlInterop()->ResetPipelineState();
    const auto vertexInput = m_device->CreateVertexInput({}); // No buffers: gl_VertexID only.
    commands.SetVertexInput(vertexInput);
    EXPECT_FALSE(drawReachesGl());
    EXPECT_FALSE(drawReachesGl());

    Device::PipelineDesc desc;
    desc.shader = shader.Handle();
    Device::SetPipeline(*m_device, desc);
    EXPECT_TRUE(drawReachesGl());

    // An unknown handle is no pipeline.
    Device::SetPipeline(*m_device, desc);
    commands.SetPipeline(Device::PipelineHandle{12345});
    EXPECT_FALSE(drawReachesGl());

    // A pipeline and no vertex input: skipped too (core GL has no draws without a vertex array).
    Device::SetPipeline(*m_device, desc);
    commands.SetVertexInput({});
    EXPECT_FALSE(drawReachesGl());
    EXPECT_FALSE(drawReachesGl());
    commands.SetVertexInput(vertexInput);
    EXPECT_TRUE(drawReachesGl());

    projectm_set_log_callback(nullptr, true, nullptr);
    projectm_set_log_level(PROJECTM_LOG_LEVEL_NOTSET, true);
    // Each mistake is logged once.
    EXPECT_EQ(std::count_if(logged.begin(), logged.end(), [](const std::string& message) {
                  return message.find("without a pipeline") != std::string::npos;
              }),
              1);
    EXPECT_EQ(std::count_if(logged.begin(), logged.end(), [](const std::string& message) {
                  return message.find("unknown or destroyed pipeline") != std::string::npos;
              }),
              1);
    EXPECT_EQ(std::count_if(logged.begin(), logged.end(), [](const std::string& message) {
                  return message.find("without a vertex input") != std::string::npos;
              }),
              1);
    m_device->GlInterop()->ResetPipelineState();
    m_device->DestroyVertexInput(vertexInput);
    EXPECT_EQ(glGetError(), static_cast<GLenum>(GL_NO_ERROR));
}

TEST_F(RenderDeviceTest, ClearsIgnoreAndKeepThePipelineMasks)
{
    libprojectM::Renderer::Shader shader;
    shader.CompileProgram(SamplingModule());
    auto& commands = m_device->Commands();
    const auto texture = CreateColorTexture();
    const auto target = CreateTarget(texture);
    const Device::RenderPassDesc pass{target, Device::Rect{0, 0, kWidth, kHeight}};

    // A pipeline that writes no alpha.
    Device::PipelineDesc desc;
    desc.shader = shader.Handle();
    desc.targets[0].writeAlpha = false;
    Device::SetPipeline(*m_device, desc);

    commands.BeginRenderPass(pass);
    commands.Clear(Device::ClearColor, {1.0f, 0.0f, 1.0f, 1.0f});
    commands.EndRenderPass();
    auto pixels = ReadTarget(target);
    EXPECT_EQ(pixels[0], 255);
    EXPECT_EQ(pixels[3], 255) << "Clear() writes alpha whatever the pipeline masks";

    if (m_device->GlInterop() != nullptr)
    {
        std::array<GLboolean, 4> mask{};
        glGetBooleanv(GL_COLOR_WRITEMASK, mask.data());
        EXPECT_EQ(mask[3], GL_FALSE) << "the pipeline's mask is back after the clear";
    }

    // Alpha only, as the WASM host fills the alpha of an opaque frame.
    commands.BeginRenderPass(pass);
    commands.Clear(Device::ClearColor, {0.0f, 0.0f, 0.0f, 0.0f});
    commands.ClearColorAttachment(0, {1.0f, 1.0f, 1.0f, 1.0f}, {false, false, false, true});
    commands.EndRenderPass();
    pixels = ReadTarget(target);
    EXPECT_EQ(pixels[0], 0);
    EXPECT_EQ(pixels[1], 0);
    EXPECT_EQ(pixels[2], 0);
    EXPECT_EQ(pixels[3], 255);

    EndFrame();
    m_device->DestroyRenderTarget(target);
    m_device->DestroyTexture(texture);
    EXPECT_EQ(Errors(), 0u);
}

TEST_F(RenderDeviceTest, MinimumBlendLimitsAFloatTarget)
{
    if (!m_device->CanRenderTo(Device::TextureFormat::RGBA16F))
    {
        GTEST_SKIP() << "no renderable 16-bit float format";
    }
    EXPECT_TRUE(m_device->CanRenderTo(Device::TextureFormat::RGBA8));
    EXPECT_TRUE(m_device->CanRenderTo(Device::TextureFormat::RGBA16F)) << "the second answer comes from the cache";

    libprojectM::Renderer::Shader shader;
    shader.CompileProgram(SamplingModule());
    auto& commands = m_device->Commands();
    const auto vertexInput = m_device->CreateVertexInput({});
    const auto floatTexture = [&] {
        Device::TextureDesc desc;
        desc.width = kWidth;
        desc.height = kHeight;
        desc.format = Device::TextureFormat::RGBA16F;
        desc.sampling = Device::TextureSampling{Device::FilterMode::Nearest, Device::WrapMode::ClampToEdge};
        return m_device->CreateTexture(desc, nullptr);
    };
    const std::array<Device::TextureHandle, 4> textures{floatTexture(), floatTexture(), CreateColorTexture(), CreateColorTexture()};
    std::array<Device::RenderTargetHandle, 4> targets{};
    std::transform(textures.begin(), textures.end(), targets.begin(), [this](const auto texture) { return CreateTarget(texture); });
    const auto& [image, scaled, white, result] = targets;

    const auto clear = [&](Device::RenderTargetHandle target, const std::array<float, 4>& color) {
        commands.BeginRenderPass(ClearPass(target, color));
        commands.EndRenderPass();
    };
    const auto draw = [&](Device::RenderTargetHandle target, Device::TextureHandle source, const Device::BlendState& blend) {
        commands.BeginRenderPass({target, Device::Rect{0, 0, kWidth, kHeight}});
        Device::PipelineDesc pipeline;
        pipeline.shader = shader.Handle();
        pipeline.WithBlend(blend);
        Device::SetPipeline(*m_device, pipeline);
        commands.SetVertexInput(vertexInput);
        Device::BindGroupDesc group;
        group.AddTexture({0, Device::TextureTarget::Texture2D, source, {}});
        commands.SetBindGroup(group, {});
        commands.Draw(0, 3);
        commands.EndRenderPass();
    };

    clear(white, {1.0f, 1.0f, 1.0f, 1.0f});
    for (const bool limited : {false, true})
    {
        SCOPED_TRACE(limited);
        clear(image, {3.0f, 0.5f, 0.0f, 1.0f});
        if (limited)
        {
            draw(image, textures[2], Device::BlendState::Minimum());
        }
        // A quarter of it fits 8 bits either way.
        clear(scaled, {0.25f, 0.25f, 0.25f, 1.0f});
        draw(scaled, textures[0], Device::BlendState::Factors(Device::BlendFactor::Zero, Device::BlendFactor::SourceColor));
        commands.Blit(scaled, Device::AttachmentPoint::Color0, {0, 0, kWidth, kHeight}, result, {0, 0, kWidth, kHeight}, Device::FilterMode::Nearest);
        const auto pixels = ReadTarget(result);
        EXPECT_NEAR(pixels[0], limited ? 64 : 191, 1);
        EXPECT_NEAR(pixels[1], 32, 1);
        EXPECT_EQ(pixels[2], 0);
    }

    EndFrame();
    m_device->DestroyVertexInput(vertexInput);
    for (const auto target : targets)
    {
        m_device->DestroyRenderTarget(target);
    }
    for (const auto texture : textures)
    {
        m_device->DestroyTexture(texture);
    }
    EXPECT_EQ(Errors(), 0u);
}

TEST_F(GlDeviceTest, CaptureRestoreRoundTrip)
{
    libprojectM::Renderer::Shader shader;
    shader.CompileProgram(std::string(kShaderHeader) + kVertexBody, std::string(kShaderHeader) + kFragmentBody);
    auto& commands = m_device->Commands();
    const auto texture = CreateColorTexture();
    const auto target = CreateTarget(texture);

    Device::PipelineDesc blended;
    blended.shader = shader.Handle();
    blended.WithBlend(Device::BlendState::Alpha());
    blended.targets[0].blend.function.operation = Device::BlendOperation::Min;
    blended.depthStencil.depthWrite = false;
    Device::SetPipeline(*m_device, blended);
    commands.SetViewport({1, 2, 3, 4});
    // Host state the device has no setter for: the host sets it and says so.
    glEnable(GL_SCISSOR_TEST);
    glScissor(2, 1, 5, 6);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, texture.id);
    glActiveTexture(GL_TEXTURE3);
    glBindFramebuffer(GL_FRAMEBUFFER, target.id);
    m_device->GlInterop()->InvalidateState();
    const auto saved = m_device->GlInterop()->CaptureState();

    EXPECT_TRUE(saved.blendEnabled);
    EXPECT_EQ(saved.blendFunction.sourceColor, Device::BlendFactor::SourceAlpha);
    EXPECT_EQ(saved.blendFunction.destinationColor, Device::BlendFactor::OneMinusSourceAlpha);
    EXPECT_FALSE(saved.depthMask);
    EXPECT_EQ(saved.viewport, (Device::Rect{1, 2, 3, 4}));
    EXPECT_TRUE(saved.scissorEnabled);
    EXPECT_EQ(saved.scissorBox, (Device::Rect{2, 1, 5, 6}));
    EXPECT_EQ(saved.activeTextureUnit, 3);
    EXPECT_EQ(saved.unit0Texture2D, texture);
    EXPECT_EQ(saved.drawTarget, target);

    // Knock everything over, then put it back.
    Device::PipelineDesc replace;
    replace.shader = shader.Handle();
    replace.WithBlend(Device::BlendState::Factors(Device::BlendFactor::One, Device::BlendFactor::Zero));
    Device::SetPipeline(*m_device, replace);
    commands.SetViewport({0, 0, kWidth, kHeight});
    glDisable(GL_SCISSOR_TEST);
    glScissor(0, 0, kWidth, kHeight);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, 0);
    m_device->GlInterop()->InvalidateState();
    m_device->GlInterop()->BindRenderTarget(Device::TargetBinding::ReadDraw, {});
    m_device->GlInterop()->RestoreState(saved);

    const auto restored = m_device->GlInterop()->CaptureState();
    EXPECT_EQ(restored.blendEnabled, saved.blendEnabled);
    EXPECT_EQ(restored.blendFunction.sourceColor, saved.blendFunction.sourceColor);
    EXPECT_EQ(restored.blendFunction.destinationColor, saved.blendFunction.destinationColor);
    EXPECT_EQ(restored.blendFunction.sourceAlpha, saved.blendFunction.sourceAlpha);
    EXPECT_EQ(restored.blendFunction.destinationAlpha, saved.blendFunction.destinationAlpha);
    EXPECT_EQ(saved.blendFunction.operation, Device::BlendOperation::Min);
    EXPECT_EQ(restored.blendFunction.operation, saved.blendFunction.operation);
    EXPECT_EQ(restored.depthMask, saved.depthMask);
    EXPECT_EQ(restored.viewport, saved.viewport);
    EXPECT_EQ(restored.scissorEnabled, saved.scissorEnabled);
    EXPECT_EQ(restored.scissorBox, saved.scissorBox);
    EXPECT_EQ(restored.activeTextureUnit, saved.activeTextureUnit);
    EXPECT_EQ(restored.unit0Texture2D, saved.unit0Texture2D);
    EXPECT_EQ(restored.drawTarget, saved.drawTarget);

    // Leave the shared context as other tests expect it.
    Device::SetPipeline(*m_device, replace);
    m_device->GlInterop()->ResetPipelineState();
    glDisable(GL_SCISSOR_TEST);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, 0);
    m_device->GlInterop()->InvalidateState();
    m_device->GlInterop()->BindRenderTarget(Device::TargetBinding::ReadDraw, {});
    m_device->DestroyRenderTarget(target);
    m_device->DestroyTexture(texture);
    EXPECT_EQ(glGetError(), static_cast<GLenum>(GL_NO_ERROR));
}

TEST_F(RenderDeviceTest, ValidationReportsARealFeedbackDraw)
{
    // On before the program links: the tracker learns its sampler uniforms at link time.
    m_device->Validation().SetEnabled(true);
    std::vector<std::string> logged;
    projectm_set_log_callback(&CollectLog, true, &logged);
    projectm_set_log_level(PROJECTM_LOG_LEVEL_WARN, true);

    libprojectM::Renderer::Shader shader;
    shader.CompileProgram(SamplingModule());

    auto& commands = m_device->Commands();
    const auto feedback = CreateColorTexture();
    const auto other = CreateColorTexture();
    const auto target = CreateTarget(feedback);
    const auto vertexInput = m_device->CreateVertexInput({});

    commands.BeginRenderPass({target, Device::Rect{0, 0, kWidth, kHeight}});
    Device::PipelineDesc pipeline;
    pipeline.shader = shader.Handle();
    Device::SetPipeline(*m_device, pipeline);
    commands.SetVertexInput(vertexInput);

    // Unit 0 holds another texture; the target's own texture on unit 1 is never sampled.
    Device::BindGroupDesc safe;
    safe.AddTexture({0, Device::TextureTarget::Texture2D, other, {}});
    safe.AddTexture({1, Device::TextureTarget::Texture2D, feedback, {}});
    commands.SetBindGroup(safe, {});
    commands.Draw(0, 3);
    EXPECT_EQ(m_device->Validation().HazardCount(), 0u);

    // Now the program samples the texture it renders to.
    Device::BindGroupDesc sampled;
    sampled.AddTexture({0, Device::TextureTarget::Texture2D, feedback, {}});
    commands.SetBindGroup(sampled, {});
    commands.Draw(0, 3);
    EXPECT_EQ(m_device->Validation().HazardCount(), 1u);
    commands.EndRenderPass();

    // Hosts see it through the log callback, once per distinct hazard.
    projectm_set_log_callback(nullptr, true, nullptr);
    projectm_set_log_level(PROJECTM_LOG_LEVEL_NOTSET, true);
    EXPECT_EQ(std::count_if(logged.begin(), logged.end(), [](const std::string& message) {
                  return message.find("[RenderDevice] Feedback hazard") != std::string::npos;
              }),
              1);

    EndFrame(); // Also unbinds units 0 and 1.
    m_device->DestroyVertexInput(vertexInput);
    m_device->DestroyRenderTarget(target);
    m_device->DestroyTexture(other);
    m_device->DestroyTexture(feedback);
    // The feedback draw itself is undefined behaviour, not a GL error; the WebGPU device skips it.
    EXPECT_EQ(Errors(), 0u);
}

TEST_F(GlDeviceTest, ValidationReportsGlErrorsOncePerOperation)
{
    std::vector<std::string> logged;
    projectm_set_log_callback(&CollectLog, true, &logged);
    projectm_set_log_level(PROJECTM_LOG_LEVEL_WARN, true);
    auto& commands = m_device->Commands();
    const auto countGlErrors = [&logged] {
        return std::count_if(logged.begin(), logged.end(), [](const std::string& message) {
            return message.find("[RenderDevice] GL error 0x0501 after Draw") != std::string::npos;
        });
    };

    libprojectM::Renderer::Shader shader;
    shader.CompileProgram(std::string(kShaderHeader) + kVertexBody, std::string(kShaderHeader) + kFragmentBody);
    Device::PipelineDesc pipeline;
    pipeline.shader = shader.Handle();
    Device::SetPipeline(*m_device, pipeline);
    const auto vertexInput = m_device->CreateVertexInput({});
    commands.SetVertexInput(vertexInput);

    // Off: the device leaves the error for whoever polls next.
    commands.Draw(0, -1); // GL_INVALID_VALUE
    EXPECT_EQ(countGlErrors(), 0);
    EXPECT_EQ(glGetError(), static_cast<GLenum>(GL_INVALID_VALUE));

    // On: drained and logged, once however often the same operation fails.
    m_device->Validation().SetEnabled(true);
    commands.Draw(0, -1);
    commands.Draw(0, -1);
    m_device->Validation().SetEnabled(false);
    m_device->GlInterop()->ResetPipelineState();
    m_device->DestroyVertexInput(vertexInput);

    projectm_set_log_callback(nullptr, true, nullptr);
    projectm_set_log_level(PROJECTM_LOG_LEVEL_NOTSET, true);
    EXPECT_EQ(countGlErrors(), 1);
    EXPECT_EQ(glGetError(), static_cast<GLenum>(GL_NO_ERROR));
}

namespace {

// Reads its colour from a uniform block (B1.3): std140, bound to a slot after linking.
constexpr const char* kBlockFragmentBody = R"(
layout(std140) uniform TestBlock
{
    vec4 padding;
    vec4 color;
};
out vec4 fragColor;
void main()
{
    fragColor = color;
}
)";

constexpr const char* kBlockFragmentWgsl = R"(
struct Block { padding: vec4f, color: vec4f }
@group(0) @binding(2) var<uniform> TestBlock: Block;
@fragment fn fs_main() -> @location(0) vec4f
{
    return TestBlock.color;
}
)";

struct TestBlockData {
    std::array<float, 4> padding{};
    std::array<float, 4> color{};
};

} // namespace

TEST_F(RenderDeviceTest, DrawsReadTheirUniformBufferRange)
{
    libprojectM::Renderer::Shader shader;
    shader.SetUniformBlockBinding("TestBlock", 2); // Part of the compile's layout.
    shader.SetUniformBlockBinding("NoSuchBlock", 3); // Not in the program: ignored.
    shader.CompileProgram(Module(kVertexBody, kBlockFragmentBody, kVertexWgsl, kBlockFragmentWgsl));

    auto& commands = m_device->Commands();
    const auto texture = CreateColorTexture();
    const auto target = CreateTarget(texture);
    const auto vertexInput = m_device->CreateVertexInput({});

    libprojectM::Renderer::UniformRingBuffer ring(1024);
    ring.BeginFrame();
    Device::PipelineDesc pipeline;
    pipeline.shader = shader.Handle();

    // Two draws in one frame, each with its own range: the second must not overwrite the first.
    const std::array<std::array<float, 4>, 2> colors{{{1.0f, 0.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 1.0f, 1.0f}}};
    std::array<libprojectM::Renderer::UniformRingBuffer::Range, 2> ranges{};
    for (size_t i = 0; i < colors.size(); i++)
    {
        commands.BeginRenderPass({target, Device::Rect{0, 0, kWidth, kHeight}});
        Device::SetPipeline(*m_device, pipeline);
        commands.SetVertexInput(vertexInput);
        TestBlockData data;
        data.color = colors[i];
        ranges[i] = ring.WriteAndBind(2, &data, sizeof(data));
        commands.Draw(0, 3);
        commands.EndRenderPass();

        const auto pixels = ReadTarget(target);
        EXPECT_EQ(pixels[0], i == 0 ? 255 : 0);
        EXPECT_EQ(pixels[2], i == 0 ? 0 : 255);
    }
    const size_t alignment = m_device->UniformBufferOffsetAlignment();
    EXPECT_EQ(ranges[0].offset % alignment, 0u);
    EXPECT_EQ(ranges[1].offset % alignment, 0u);
    EXPECT_GE(ranges[1].offset, ranges[0].offset + sizeof(TestBlockData));
    EXPECT_EQ(ranges[0].buffer, ranges[1].buffer);

    EndFrame();
    if (m_device->GlInterop() != nullptr)
    {
        GLint bound{-1};
        glGetIntegeri_v(GL_UNIFORM_BUFFER_BINDING, 2, &bound);
        EXPECT_EQ(bound, 0) << "the end of the frame unbinds the slot";
    }
    m_device->DestroyVertexInput(vertexInput);
    m_device->DestroyRenderTarget(target);
    m_device->DestroyTexture(texture);
    EXPECT_EQ(Errors(), 0u);
}

TEST_F(RenderDeviceTest, UniformRingAllocatesOnceAndWraps)
{
    const size_t alignment = m_device->UniformBufferOffsetAlignment();
    const size_t capacity = 4 * alignment;
    libprojectM::Renderer::UniformRingBuffer ring(capacity);
    std::array<float, 4> data{};

    // Three ranges a frame in room for four: frames wrap around the buffer without growing it.
    // Each write differs from the one before (an identical one reuses its range).
    size_t lastOffset{};
    for (int frame = 0; frame < 10; frame++)
    {
        ring.BeginFrame();
        std::vector<size_t> offsets;
        for (int draw = 0; draw < 3; draw++)
        {
            data[0] = static_cast<float>(draw);
            const auto range = ring.Write(data.data(), sizeof(data));
            EXPECT_EQ(range.offset % alignment, 0u);
            EXPECT_LE(range.offset + range.size, capacity);
            offsets.push_back(range.offset);
            lastOffset = range.offset;
        }
        std::sort(offsets.begin(), offsets.end());
        EXPECT_EQ(std::unique(offsets.begin(), offsets.end()), offsets.end()) << "frame " << frame << " reused a range";
        EXPECT_LE(ring.FrameBytes(), capacity);
    }
    EXPECT_EQ(ring.Allocations(), 1u);
    EXPECT_EQ(ring.Capacity(), capacity);
    EXPECT_GT(lastOffset, 0u);

    // A frame that needs more than the buffer grows it once; the frames after fit.
    ring.BeginFrame();
    for (int draw = 0; draw < 6; draw++)
    {
        data[0] = static_cast<float>(draw);
        ring.Write(data.data(), sizeof(data));
    }
    EXPECT_EQ(ring.Allocations(), 2u);
    EXPECT_GE(ring.Capacity(), 6 * alignment);
    for (int frame = 0; frame < 4; frame++)
    {
        ring.BeginFrame();
        for (int draw = 0; draw < 6; draw++)
        {
            data[0] = static_cast<float>(draw);
            ring.Write(data.data(), sizeof(data));
        }
    }
    EXPECT_EQ(ring.Allocations(), 2u);
    EXPECT_EQ(Errors(), 0u);
}

TEST_F(RenderDeviceTest, UniformRingReusesTheRangeOfAnIdenticalWrite)
{
    libprojectM::Renderer::UniformRingBuffer ring(*m_device, 4096);
    std::array<float, 4> data{1.0f, 2.0f, 3.0f, 4.0f};

    ring.BeginFrame();
    const auto first = ring.Write(data.data(), sizeof(data));
    const auto again = ring.Write(data.data(), sizeof(data));
    EXPECT_EQ(again.offset, first.offset) << "the same bytes as the previous write";
    EXPECT_EQ(ring.ReusedWrites(), 1u);

    data[3] = 5.0f;
    const auto changed = ring.Write(data.data(), sizeof(data));
    EXPECT_NE(changed.offset, first.offset);
    data[3] = 4.0f;
    const auto back = ring.Write(data.data(), sizeof(data));
    EXPECT_NE(back.offset, first.offset) << "only the previous write is reused";

    // Not across frames: the next frame may overwrite this one's ranges.
    ring.BeginFrame();
    const auto nextFrame = ring.Write(data.data(), sizeof(data));
    EXPECT_NE(nextFrame.offset, back.offset);
    EXPECT_EQ(ring.ReusedWrites(), 1u);
    EXPECT_EQ(Errors(), 0u);
}

TEST_F(RenderDeviceTest, UniformRingWithoutFramesWrapsInsteadOfGrowing)
{
    // A ring nobody starts frames on (a UniformBlockWriter's own, outside engines).
    const size_t alignment = m_device->UniformBufferOffsetAlignment();
    libprojectM::Renderer::UniformRingBuffer ring(*m_device, 4 * alignment);
    std::array<float, 4> data{};
    for (int draw = 0; draw < 64; draw++)
    {
        data[0] = static_cast<float>(draw); // No two writes alike.
        const auto range = ring.Write(data.data(), sizeof(data));
        EXPECT_LE(range.offset + range.size, ring.Capacity());
    }
    EXPECT_EQ(ring.Allocations(), 1u);
    EXPECT_EQ(ring.Capacity(), 4 * alignment);
    EXPECT_EQ(Errors(), 0u);
}

TEST_F(GlDeviceTest, UniformBlockWriterUsesTheEngineRingInsideAnEngine)
{
    // Outside any engine each writer has a ring of its own (the process device is not tied to
    // one GL context); inside one, every writer uses the engine's.
    libprojectM::Renderer::UniformBlockWriter writer;
    libprojectM::Renderer::UniformBlockWriter other;
    auto& own = writer.Ring();
    EXPECT_EQ(&writer.Ring(), &own);
    EXPECT_NE(&other.Ring(), &own);
    EXPECT_EQ(own.Capacity(), libprojectM::Renderer::UniformBlockWriter::OwnRingCapacity);

    libprojectM::EngineContext engine;
    libprojectM::Renderer::UniformRingBuffer engineRing(*engine.RenderDevice());
    engine.SetUniformRing(&engineRing);
    {
        const libprojectM::ScopedEngineContext scope(engine);
        EXPECT_EQ(&writer.Ring(), &engineRing);
        EXPECT_EQ(&other.Ring(), &engineRing);

        // A write binds the block's slot.
        const auto range = writer.Write(libprojectM::Renderer::SpriteUniforms{3});
        GLint bound{};
        glGetIntegeri_v(GL_UNIFORM_BUFFER_BINDING, libprojectM::Renderer::SpriteUniforms::Slot, &bound);
        EXPECT_EQ(static_cast<uint32_t>(bound), range.buffer.id);
        engine.RenderDevice()->GlInterop()->ResetPipelineState();
    }
    EXPECT_EQ(&writer.Ring(), &own);
    engine.SetUniformRing(nullptr);
    EXPECT_EQ(glGetError(), static_cast<GLenum>(GL_NO_ERROR));
}

TEST_F(RenderDeviceTest, RenderPassesAreTrackedAndInterruptible)
{
    m_device->Validation().SetEnabled(true);
    auto& commands = m_device->Commands();
    const auto texture = CreateColorTexture();
    const auto other = CreateColorTexture();
    const auto target = CreateTarget(texture);
    const auto otherTarget = CreateTarget(other);
    EXPECT_EQ(commands.CurrentRenderPass(), nullptr);

    Device::RenderPassDesc outer;
    outer.target = target;
    outer.viewport = Device::Rect{0, 0, kWidth, kHeight};
    outer.load = Device::LoadOp::Clear;
    outer.clearColor = {1.0f, 0.0f, 0.0f, 1.0f};
    outer.label = "outer";
    commands.BeginRenderPass(outer);
    ASSERT_NE(commands.CurrentRenderPass(), nullptr);
    EXPECT_EQ(commands.CurrentRenderPass()->target, target);

    {
        // Ends the outer pass; another pass runs; the outer one resumes, keeping its contents.
        const Device::ScopedPassInterruption interruption(commands);
        EXPECT_EQ(commands.CurrentRenderPass(), nullptr);
        Device::RenderPassDesc inner;
        inner.target = otherTarget;
        inner.load = Device::LoadOp::Clear;
        inner.clearColor = {0.0f, 1.0f, 0.0f, 1.0f};
        inner.label = "inner";
        commands.BeginRenderPass(inner);
        commands.EndRenderPass();
    }
    ASSERT_NE(commands.CurrentRenderPass(), nullptr);
    EXPECT_EQ(commands.CurrentRenderPass()->target, target);
    EXPECT_EQ(commands.CurrentRenderPass()->load, Device::LoadOp::Load);
    if (auto* gl = m_device->GlInterop())
    {
        EXPECT_EQ(gl->BoundRenderTarget(Device::TargetBinding::Draw), target);
    }
    commands.EndRenderPass();
    EXPECT_EQ(m_device->Validation().PassViolationCount(), 0u);
    EXPECT_EQ(m_device->Validation().PassCount(), 3u);

    const auto red = ReadTarget(target);
    EXPECT_EQ(red[0], 255);
    EXPECT_EQ(red[1], 0);
    const auto green = ReadTarget(otherTarget);
    EXPECT_EQ(green[0], 0);
    EXPECT_EQ(green[1], 255);

    // A pass begun inside another, and one still open at the end of a frame, are reported.
    commands.BeginRenderPass(outer);
    commands.BeginRenderPass(outer);
    EndFrame();
    EXPECT_EQ(commands.CurrentRenderPass(), nullptr);
    EXPECT_EQ(m_device->Validation().PassViolationCount(), 2u);

    m_device->DestroyRenderTarget(otherTarget);
    m_device->DestroyRenderTarget(target);
    m_device->DestroyTexture(other);
    m_device->DestroyTexture(texture);
    EXPECT_EQ(Errors(), 0u);
}

namespace {

// Outputs 0, 1 and 2: red, green and blue.
constexpr const char* kThreeOutputsBody = R"(
layout(location = 0) out vec4 first;
layout(location = 1) out vec4 second;
layout(location = 2) out vec4 third;
void main()
{
    first = vec4(1.0, 0.0, 0.0, 1.0);
    second = vec4(0.0, 1.0, 0.0, 1.0);
    third = vec4(0.0, 0.0, 1.0, 1.0);
}
)";

constexpr const char* kThreeOutputsWgsl = R"(
struct Outputs { @location(0) first: vec4f, @location(1) second: vec4f, @location(2) third: vec4f }
@fragment fn fs_main() -> Outputs
{
    return Outputs(vec4f(1.0, 0.0, 0.0, 1.0), vec4f(0.0, 1.0, 0.0, 1.0), vec4f(0.0, 0.0, 1.0, 1.0));
}
)";

} // namespace

// A fragment output writes the colour slot of its number, whatever the other slots hold. A preset with
// feedback buffers empties slot 1 (the motion vectors) before slot 2 on every frame; GLES and WebGL 2
// refuse draw buffers that skip a slot instead of naming GL_NONE (GL_INVALID_OPERATION).
TEST_F(RenderDeviceTest, FragmentOutputsKeepTheirSlotAcrossGaps)
{
    using Pixel = std::array<uint8_t, 4>;
    constexpr Pixel red{255, 0, 0, 255};
    constexpr Pixel green{0, 255, 0, 255};
    constexpr Pixel blue{0, 0, 255, 255};
    constexpr Pixel white{255, 255, 255, 255};
    constexpr Pixel black{0, 0, 0, 255};

    auto& commands = m_device->Commands();
    const std::array<Device::TextureHandle, 3> textures{CreateColorTexture(), CreateColorTexture(), CreateColorTexture()};
    const std::array<Device::RenderTargetHandle, 3> readers{CreateTarget(textures[0]), CreateTarget(textures[1]), CreateTarget(textures[2])};
    const auto pixel = [&](size_t index) {
        const auto pixels = ReadTarget(readers.at(index));
        return Pixel{pixels[0], pixels[1], pixels[2], pixels[3]};
    };

    libprojectM::Renderer::Shader shader;
    shader.CompileProgram(Module(kVertexBody, kThreeOutputsBody, kVertexWgsl, kThreeOutputsWgsl));
    Device::PipelineDesc pipeline;
    pipeline.shader = shader.Handle();
    const auto input = m_device->CreateVertexInput({});

    const auto draw = [&](Device::RenderTargetHandle target, const std::array<float, 4>& clear) {
        commands.BeginRenderPass(ClearPass(target, clear));
        Device::SetPipeline(*m_device, pipeline);
        commands.SetVertexInput(input);
        commands.Draw(0, 3);
        commands.EndRenderPass();
    };

    Device::RenderTargetDesc attachments;
    attachments.color = {textures[0], textures[1], textures[2]};
    const auto target = m_device->CreateRenderTarget(attachments);
    ASSERT_TRUE(m_device->ValidateRenderTarget(target).complete);
    draw(target, {1.0f, 1.0f, 1.0f, 1.0f});
    EXPECT_EQ(pixel(0), red);
    EXPECT_EQ(pixel(1), green);
    EXPECT_EQ(pixel(2), blue);
    EXPECT_EQ(Errors(), 0u);

    // Slot 1 empties: output 1 is dropped, and output 2 still writes slot 2.
    commands.BeginRenderPass(ClearPass(readers[1], {1.0f, 1.0f, 1.0f, 1.0f}));
    commands.EndRenderPass();
    attachments.color.at(1) = {};
    m_device->UpdateRenderTarget(target, attachments);
    EXPECT_EQ(Errors(), 0u);
    ASSERT_TRUE(m_device->ValidateRenderTarget(target).complete);
    draw(target, {0.0f, 0.0f, 0.0f, 1.0f});
    EXPECT_EQ(pixel(0), red);
    EXPECT_EQ(pixel(1), white) << "the detached texture is not written";
    EXPECT_EQ(pixel(2), blue);

    // Clears skip the empty slot too, all at once or by output.
    commands.BeginRenderPass(ClearPass(target, {0.0f, 0.0f, 0.0f, 1.0f}));
    commands.ClearColorAttachment(1, {1.0f, 0.0f, 0.0f, 1.0f});
    commands.ClearColorAttachment(2, {0.0f, 1.0f, 0.0f, 1.0f});
    commands.EndRenderPass();
    EXPECT_EQ(pixel(0), black);
    EXPECT_EQ(pixel(1), white);
    EXPECT_EQ(pixel(2), green);

    // Slot 0 empty as well, then the full set again.
    attachments.color.at(0) = {};
    m_device->UpdateRenderTarget(target, attachments);
    draw(target, {0.0f, 0.0f, 0.0f, 1.0f});
    EXPECT_EQ(pixel(0), black);
    EXPECT_EQ(pixel(2), blue);
    attachments.color = {textures[0], textures[1], textures[2]};
    m_device->UpdateRenderTarget(target, attachments);
    draw(target, {0.0f, 0.0f, 0.0f, 1.0f});
    EXPECT_EQ(pixel(0), red);
    EXPECT_EQ(pixel(1), green);
    EXPECT_EQ(pixel(2), blue);

    EndFrame();
    m_device->DestroyVertexInput(input);
    m_device->DestroyRenderTarget(target);
    for (size_t index = 0; index < textures.size(); index++)
    {
        m_device->DestroyRenderTarget(readers.at(index));
        m_device->DestroyTexture(textures.at(index));
    }
    EXPECT_EQ(Errors(), 0u);
}

namespace {

// Samples unit 0 and reads a colour multiplier from a uniform block, for bind group tests.
constexpr const char* kBindGroupFragmentBody = R"(
uniform sampler2D source;
layout(std140) uniform TestBlock
{
    vec4 padding;
    vec4 color;
};
out vec4 fragColor;
void main()
{
    fragColor = texture(source, vec2(0.5)) * color;
}
)";

constexpr const char* kBindGroupFragmentWgsl = R"(
struct Block { padding: vec4f, color: vec4f }
@group(0) @binding(1) var<uniform> TestBlock: Block;
@group(1) @binding(0) var source_tex: texture_2d<f32>;
@group(1) @binding(1) var source_smp: sampler;
@fragment fn fs_main() -> @location(0) vec4f
{
    return textureSample(source_tex, source_smp, vec2f(0.5)) * TestBlock.color;
}
)";

} // namespace

TEST_F(RenderDeviceTest, BindGroupsBindTexturesSamplersAndDynamicRanges)
{
    libprojectM::Renderer::Shader shader;
    shader.SetUniformBlockBinding("TestBlock", 1);
    shader.CompileProgram(Module(kVertexBody, kBindGroupFragmentBody, kVertexWgsl, kBindGroupFragmentWgsl,
                                 Device::BindGroupLayoutDesc{}.AddTexture("source", 0)));

    auto& commands = m_device->Commands();
    const auto white = CreateColorTexture();
    const auto target = CreateTarget(CreateColorTexture());
    {
        // Fill the source with white.
        const auto source = CreateTarget(white);
        commands.BeginRenderPass(ClearPass(source, {1.0f, 1.0f, 1.0f, 1.0f}));
        commands.EndRenderPass();
        m_device->DestroyRenderTarget(source);
    }
    const auto sampler = m_device->CreateSampler({Device::FilterMode::Nearest, Device::WrapMode::ClampToEdge});
    libprojectM::Renderer::UniformRingBuffer ring(1024);
    ring.BeginFrame();

    Device::BindGroupDesc desc;
    desc.AddTexture({0, Device::TextureTarget::Texture2D, white, sampler});
    TestBlockData data;
    data.color = {1.0f, 0.0f, 0.0f, 1.0f};
    const auto red = ring.Write(&data, sizeof(data));
    data.color = {0.0f, 1.0f, 0.0f, 1.0f};
    const auto green = ring.Write(&data, sizeof(data));
    desc.AddUniformBuffer({1, red.buffer, 0, sizeof(TestBlockData), true});
    const auto group = m_device->CreateBindGroup(desc);
    ASSERT_TRUE(group.Valid());
    EXPECT_EQ(m_device->BindGroupCount(), 1u);
    ASSERT_NE(m_device->BindGroup(group), nullptr);
    EXPECT_TRUE(*m_device->BindGroup(group) == desc);

    const auto vertexInput = m_device->CreateVertexInput({});
    Device::PipelineDesc pipeline;
    pipeline.shader = shader.Handle();
    const auto drawWith = [&](const libprojectM::Renderer::UniformRingBuffer::Range& range) {
        commands.BeginRenderPass({target, Device::Rect{0, 0, kWidth, kHeight}});
        Device::SetPipeline(*m_device, pipeline);
        commands.SetVertexInput(vertexInput);
        const std::array<uint32_t, 1> offsets{static_cast<uint32_t>(range.offset)};
        commands.SetBindGroup(group, offsets);
        commands.Draw(0, 3);
        commands.EndRenderPass();
        return ReadTarget(target);
    };

    // One group, two draws: each reads the range its dynamic offset names.
    auto pixels = drawWith(red);
    EXPECT_EQ(pixels[0], 255);
    EXPECT_EQ(pixels[1], 0);
    pixels = drawWith(green);
    EXPECT_EQ(pixels[0], 0);
    EXPECT_EQ(pixels[1], 255);

    // A host unbinds unit 0 behind the device and says so: the group binds it again.
    if (auto* gl = m_device->GlInterop())
    {
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, 0);
        gl->InvalidateState();
    }
    pixels = drawWith(red);
    EXPECT_EQ(pixels[0], 255);

    // A texture upload on the active unit unbinds it there; the group must not skip the bind.
    const auto scratch = CreateColorTexture();
    pixels = drawWith(green);
    EXPECT_EQ(pixels[1], 255);
    m_device->DestroyTexture(scratch);

    m_device->DestroyBindGroup(group);
    EXPECT_EQ(m_device->BindGroupCount(), 0u);
    EXPECT_EQ(m_device->BindGroup(group), nullptr);
    commands.SetBindGroup(group, {}); // Destroyed: ignored.

    // The end of a frame leaves no texture or sampler on the units bind groups used.
    EndFrame();
    if (m_device->GlInterop() != nullptr)
    {
        GLint boundTexture{-1};
        GLint boundSampler{-1};
        glActiveTexture(GL_TEXTURE0);
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &boundTexture);
        glGetIntegerv(GL_SAMPLER_BINDING, &boundSampler);
        EXPECT_EQ(boundTexture, 0);
        EXPECT_EQ(boundSampler, 0);
    }
    m_device->DestroyVertexInput(vertexInput);
    m_device->DestroySampler(sampler);
    m_device->DestroyRenderTarget(target);
    m_device->DestroyTexture(white);
    EXPECT_EQ(Errors(), 0u);
}

TEST_F(GlDeviceTest, BindGroupCacheForgetsDeletedTextures)
{
    // GL reuses a deleted texture's name: a cached "unit 0 holds texture N" must not survive the
    // delete, or a group holding the new texture N would skip binding it.
    auto& commands = m_device->Commands();
    const auto first = CreateColorTexture();
    Device::BindGroupDesc desc;
    desc.AddTexture({0, Device::TextureTarget::Texture2D, first, {}});
    const auto group = m_device->CreateBindGroup(desc);
    commands.SetBindGroup(group, {});
    m_device->DestroyTexture(first);

    GLint bound{-1};
    glActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &bound);
    EXPECT_EQ(bound, 0);

    const auto second = CreateColorTexture(); // Often the same name as the first.
    Device::BindGroupDesc secondDesc;
    secondDesc.AddTexture({0, Device::TextureTarget::Texture2D, second, {}});
    const auto secondGroup = m_device->CreateBindGroup(secondDesc);
    commands.SetBindGroup(secondGroup, {});
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &bound);
    EXPECT_EQ(static_cast<uint32_t>(bound), second.id);

    m_device->GlInterop()->ResetPipelineState();
    m_device->DestroyBindGroup(secondGroup);
    m_device->DestroyBindGroup(group);
    m_device->DestroyTexture(second);
    EXPECT_EQ(glGetError(), static_cast<GLenum>(GL_NO_ERROR));
}

namespace {

// Two samplers, for the layout test.
constexpr const char* kTwoSamplerFragmentBody = R"(
uniform sampler2D first;
uniform sampler2D second;
out vec4 color;
void main()
{
    color = texture(first, vec2(0.5)) + texture(second, vec2(0.5));
}
)";

// Positions from slot 0 and a colour from location 1: a buffer or a constant.
constexpr const char* kPositionVertexBody = R"(
layout(location = 0) in vec2 position;
layout(location = 1) in vec4 vertexColor;
out vec4 fragmentColor;
void main()
{
    fragmentColor = vertexColor;
    gl_Position = vec4(position, 0.0, 1.0);
}
)";

constexpr const char* kColorFragmentBody = R"(
in vec4 fragmentColor;
out vec4 color;
void main()
{
    color = fragmentColor;
}
)";

constexpr const char* kPositionVertexWgsl = R"(
struct Output { @builtin(position) position: vec4f, @location(0) color: vec4f }
@vertex fn vs_main(@location(0) position: vec2f, @location(1) color: vec4f) -> Output
{
    return Output(vec4f(position.x, -position.y, 0.0, 1.0), color);
}
)";

constexpr const char* kColorFragmentWgsl = R"(
@fragment fn fs_main(@location(0) color: vec4f) -> @location(0) vec4f
{
    return color;
}
)";

} // namespace

TEST_F(GlDeviceTest, ShaderModulesCarryTheirLanguageAndLayout)
{
    const auto language = m_device->ShadingLanguage();
#ifdef USE_GLES
    EXPECT_EQ(language.language, Device::ShaderLanguage::GlslEs300);
    EXPECT_GE(language.major, 3);
#else
    EXPECT_EQ(language.language, Device::ShaderLanguage::Glsl330);
    EXPECT_GE(language.major * 100 + language.minor, 330);
#endif

    // The layout sets each sampler's unit at link time; names the program lacks are ignored.
    libprojectM::Renderer::Shader shader;
    shader.CompileProgram(std::string(kShaderHeader) + kVertexBody, std::string(kShaderHeader) + kTwoSamplerFragmentBody,
                          Device::BindGroupLayoutDesc{}.AddTexture("first", 3).AddTexture("second", 5).AddTexture("unused", 7));
    const GLuint program = shader.Handle().id;
    GLint unit{-1};
    glGetUniformiv(program, glGetUniformLocation(program, "first"), &unit);
    EXPECT_EQ(unit, 3);
    glGetUniformiv(program, glGetUniformLocation(program, "second"), &unit);
    EXPECT_EQ(unit, 5);
    EXPECT_EQ(shader.Module().layout.UnitOf("second"), 5);
    EXPECT_EQ(shader.Module().layout.UnitOf("missing"), -1);

    // A module with no source in the device's language fails to link, and says why.
    Device::ShaderModuleDesc wgslOnly;
    wgslOnly.sources.push_back({Device::ShaderLanguage::Wgsl, "@vertex fn main() {}", "@fragment fn main() {}"});
    libprojectM::Renderer::Shader noSource;
    try
    {
        noSource.CompileProgram(wgslOnly);
        ADD_FAILURE() << "a WGSL-only module linked on GL";
    }
    catch (const libprojectM::Renderer::ShaderException& exception)
    {
        EXPECT_NE(exception.message().find("has no"), std::string::npos) << exception.message();
    }
    EXPECT_EQ(glGetError(), static_cast<GLenum>(GL_NO_ERROR));
}

TEST_F(RenderDeviceTest, ScissorIsPassStateAndCopiesIgnoreIt)
{
    auto& commands = m_device->Commands();
    const auto sourceTexture = CreateColorTexture();
    const auto source = CreateTarget(sourceTexture);
    const auto destinationTexture = CreateColorTexture();
    const auto destination = CreateTarget(destinationTexture);
    const auto at = [](const std::vector<uint8_t>& pixels, int x, int y) {
        const size_t index = (static_cast<size_t>(y) * kWidth + static_cast<size_t>(x)) * 4;
        return std::array<uint8_t, 4>{pixels[index], pixels[index + 1], pixels[index + 2], pixels[index + 3]};
    };
    constexpr std::array<uint8_t, 4> red{255, 0, 0, 255};
    constexpr std::array<uint8_t, 4> green{0, 255, 0, 255};
    constexpr std::array<uint8_t, 4> blue{0, 0, 255, 255};

    // The destination red; the source blue, then green inside a one-pixel scissor.
    commands.BeginRenderPass(ClearPass(destination, {1.0f, 0.0f, 0.0f, 1.0f}));
    commands.EndRenderPass();
    commands.BeginRenderPass(ClearPass(source, {0.0f, 0.0f, 1.0f, 1.0f}));
    commands.EndRenderPass();
    auto corner = ClearPass(source, {0.0f, 1.0f, 0.0f, 1.0f});
    corner.scissor = Device::Rect{0, 0, 1, 1};
    commands.BeginRenderPass(corner);
    commands.EndRenderPass();
    const auto sourcePixels = ReadTarget(source);
    EXPECT_EQ(at(sourcePixels, 0, 0), green);
    EXPECT_EQ(at(sourcePixels, 1, 0), blue);
    EXPECT_EQ(at(sourcePixels, kWidth - 1, kHeight - 1), blue);

    // The scissored pass left the scissor test on; a blit right after copies all of its rectangle.
    const Device::Rect all{0, 0, kWidth, kHeight};
    commands.Blit(source, Device::AttachmentPoint::Color0, all, destination, all, Device::FilterMode::Nearest);
    EXPECT_EQ(ReadTarget(destination), sourcePixels);

    // A copy into a texture, by handle, from where the area starts.
    commands.BeginRenderPass(ClearPass(destination, {1.0f, 0.0f, 0.0f, 1.0f}));
    commands.EndRenderPass();
    commands.CopyRenderTargetToTexture(source, Device::AttachmentPoint::Color0, {0, 0, kWidth - 1, kHeight}, destinationTexture);
    auto pixels = ReadTarget(destination);
    EXPECT_EQ(at(pixels, 0, 0), green);
    EXPECT_EQ(at(pixels, kWidth - 2, 0), blue);
    EXPECT_EQ(at(pixels, kWidth - 1, 0), red) << "outside the copied area";

    // Readback into a buffer at an offset, read later.
    const size_t bytes = static_cast<size_t>(kWidth) * kHeight * 4;
    constexpr size_t offset = 16;
    const auto pack = m_device->CreateBuffer({Device::BufferKind::PixelPack, bytes + offset, Device::BufferUsage::StreamRead}, nullptr);
    commands.ReadPixelsToBuffer(source, Device::AttachmentPoint::Color0, all, pack, offset);
    std::vector<uint8_t> packed(bytes);
    m_device->ReadBuffer(pack, offset, bytes, packed.data());
    EXPECT_EQ(packed, sourcePixels);

    // A pass without a scissor turns the test off again.
    auto whole = ClearPass(source, {1.0f, 0.0f, 0.0f, 1.0f});
    commands.BeginRenderPass(whole);
    commands.EndRenderPass();
    if (m_device->GlInterop() != nullptr)
    {
        EXPECT_EQ(glIsEnabled(GL_SCISSOR_TEST), GL_FALSE);
    }
    pixels = ReadTarget(source);
    EXPECT_EQ(at(pixels, kWidth - 1, kHeight - 1), red);

    EndFrame();
    m_device->DestroyBuffer(pack);
    m_device->DestroyRenderTarget(destination);
    m_device->DestroyRenderTarget(source);
    m_device->DestroyTexture(destinationTexture);
    m_device->DestroyTexture(sourceTexture);
    EXPECT_EQ(Errors(), 0u);
}

TEST_F(RenderDeviceTest, BuffersAreWrittenAndReadByHandle)
{
    const std::array<float, 4> initial{1.0f, 2.0f, 3.0f, 4.0f};
    const auto buffer = m_device->CreateBuffer({Device::BufferKind::Vertex, sizeof(initial), Device::BufferUsage::StaticDraw}, initial.data());
    ASSERT_TRUE(buffer.Valid());
    const float changed = 9.0f;
    m_device->WriteBuffer(buffer, 2 * sizeof(float), &changed, sizeof(changed));
    std::array<float, 4> read{};
    m_device->ReadBuffer(buffer, 0, sizeof(read), read.data());
    EXPECT_EQ(read, (std::array<float, 4>{1.0f, 2.0f, 9.0f, 4.0f}));

    // A new size replaces the contents.
    const std::array<float, 2> smaller{5.0f, 6.0f};
    m_device->UpdateBuffer(buffer, {Device::BufferKind::Vertex, sizeof(smaller), Device::BufferUsage::DynamicDraw}, smaller.data());
    std::array<float, 2> readSmaller{};
    m_device->ReadBuffer(buffer, 0, sizeof(readSmaller), readSmaller.data());
    EXPECT_EQ(readSmaller, smaller);

    m_device->DestroyBuffer(buffer);
    EXPECT_EQ(Errors(), 0u);
}

TEST_F(RenderDeviceTest, VertexInputsFeedThePipelinesLayout)
{
    libprojectM::Renderer::Shader shader;
    shader.CompileProgram(Module(kPositionVertexBody, kColorFragmentBody, kPositionVertexWgsl, kColorFragmentWgsl));
    auto& commands = m_device->Commands();
    const auto texture = CreateColorTexture();
    const auto target = CreateTarget(texture);

    // A quad as two indexed triangles; red from the colour buffer.
    const std::array<float, 8> positions{-1.0f, -1.0f, 1.0f, -1.0f, -1.0f, 1.0f, 1.0f, 1.0f};
    std::array<float, 16> colors{};
    for (size_t vertex = 0; vertex < 4; vertex++)
    {
        colors.at(vertex * 4) = 1.0f;
        colors.at(vertex * 4 + 3) = 1.0f;
    }
    const std::array<uint32_t, 6> indices{0, 1, 2, 2, 1, 3};
    Device::VertexInputDesc inputDesc;
    inputDesc.vertexBuffers[0] = m_device->CreateBuffer({Device::BufferKind::Vertex, sizeof(positions), Device::BufferUsage::StaticDraw}, positions.data());
    inputDesc.vertexBuffers[1] = m_device->CreateBuffer({Device::BufferKind::Vertex, sizeof(colors), Device::BufferUsage::StaticDraw}, colors.data());
    inputDesc.indexBuffer = m_device->CreateBuffer({Device::BufferKind::Index, sizeof(indices), Device::BufferUsage::StaticDraw}, indices.data());
    const auto input = m_device->CreateVertexInput(inputDesc);
    ASSERT_TRUE(input.Valid());
    // The same quad with one green colour for the whole draw: an instance-step buffer.
    const std::array<float, 4> drawColor{0.0f, 1.0f, 0.0f, 1.0f};
    auto instanceDesc = inputDesc;
    instanceDesc.vertexBuffers[1] = m_device->CreateBuffer({Device::BufferKind::Vertex, sizeof(drawColor), Device::BufferUsage::StaticDraw}, drawColor.data());
    const auto instanceInput = m_device->CreateVertexInput(instanceDesc);
    ASSERT_TRUE(instanceInput.Valid());

    // Location 1 reads a colour per vertex in one pipeline and per instance in the other.
    Device::PipelineDesc instanceColor;
    instanceColor.shader = shader.Handle();
    instanceColor.vertexLayout.AddBuffer(0, 2, 2 * sizeof(float));
    auto bufferColor = instanceColor;
    bufferColor.vertexLayout.AddBuffer(1, 4, 4 * sizeof(float));
    instanceColor.vertexLayout.AddInstanceBuffer(1, 4, 4 * sizeof(float));
    EXPECT_NE(Device::Hash(instanceColor), Device::Hash(bufferColor));

    const auto drawWith = [&](const Device::PipelineDesc& pipeline, Device::VertexInputHandle vertexInput) {
        commands.BeginRenderPass(ClearPass(target, {0.0f, 0.0f, 0.0f, 0.0f}));
        Device::SetPipeline(*m_device, pipeline);
        commands.SetVertexInput(vertexInput);
        commands.DrawIndexed(static_cast<int>(indices.size()));
        commands.EndRenderPass();
        return ReadTarget(target);
    };
    const auto expectEverywhere = [](const std::vector<uint8_t>& pixels, uint8_t red, uint8_t green) {
        for (size_t i = 0; i < pixels.size(); i += 4)
        {
            ASSERT_EQ(pixels[i], red) << "pixel " << i / 4;
            ASSERT_EQ(pixels[i + 1], green) << "pixel " << i / 4;
        }
    };
    expectEverywhere(drawWith(bufferColor, input), 255, 0);
    expectEverywhere(drawWith(instanceColor, instanceInput), 0, 255);
    expectEverywhere(drawWith(bufferColor, input), 255, 0);
    // The colour buffer of the per-vertex input read per instance: its first element, red.
    expectEverywhere(drawWith(instanceColor, input), 255, 0);
    expectEverywhere(drawWith(bufferColor, input), 255, 0);

    EndFrame();
    m_device->DestroyVertexInput(instanceInput);
    m_device->DestroyVertexInput(input);
    m_device->DestroyBuffer(instanceDesc.vertexBuffers[1]);
    m_device->DestroyBuffer(inputDesc.indexBuffer);
    m_device->DestroyBuffer(inputDesc.vertexBuffers[1]);
    m_device->DestroyBuffer(inputDesc.vertexBuffers[0]);
    m_device->DestroyRenderTarget(target);
    m_device->DestroyTexture(texture);
    EXPECT_EQ(Errors(), 0u);
}

TEST_F(RenderDeviceTest, ImagesOfThreeChannelsLoadAtAnyWidth)
{
    // GL reads rows from multiples of four bytes unless told otherwise: at a width of 5, every row but
    // the first came from the wrong place.
    constexpr int height = 3;
    for (const int width : {4, 5, 6, 7})
    {
        std::vector<uint8_t> image;
        for (int i = 0; i < width * height; i++)
        {
            image.insert(image.end(), {static_cast<uint8_t>(10 + i), static_cast<uint8_t>(100 + i), static_cast<uint8_t>(200 + i)});
        }
        Device::TextureDesc desc;
        desc.width = width;
        desc.height = height;
        desc.format = Device::TextureFormat::RGB8;
        desc.sampling = Device::TextureSampling{Device::FilterMode::Nearest, Device::WrapMode::ClampToEdge};
        const auto created = m_device->CreateTexture(desc, image.data());
        const auto written = m_device->CreateTexture(desc, nullptr);
        m_device->WriteTexture(written, desc, image.data());
        for (const auto texture : {created, written})
        {
            const auto target = CreateTarget(texture);
            std::vector<uint8_t> pixels(static_cast<size_t>(width) * height * 4);
            m_device->Commands().ReadPixels(target, Device::AttachmentPoint::Color0, {0, 0, width, height}, pixels.data());
            for (int i = 0; i < width * height; i++)
            {
                ASSERT_EQ(pixels[i * 4], 10 + i) << "width " << width << ", texel " << i;
                ASSERT_EQ(pixels[i * 4 + 1], 100 + i) << "width " << width << ", texel " << i;
                ASSERT_EQ(pixels[i * 4 + 2], 200 + i) << "width " << width << ", texel " << i;
            }
            m_device->DestroyRenderTarget(target);
            m_device->DestroyTexture(texture);
        }
    }
    EndFrame();
    EXPECT_EQ(Errors(), 0u);
}

TEST_F(GlDeviceTest, UploadsKeepTheHostsRowAlignment)
{
    glPixelStorei(GL_UNPACK_ALIGNMENT, 8);
    const std::array<uint8_t, 15> image{};
    Device::TextureDesc desc;
    desc.width = 5;
    desc.height = 1;
    desc.format = Device::TextureFormat::RGB8;
    const auto texture = m_device->CreateTexture(desc, image.data());
    GLint alignment{};
    glGetIntegerv(GL_UNPACK_ALIGNMENT, &alignment);
    EXPECT_EQ(alignment, 8);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    m_device->DestroyTexture(texture);
    EXPECT_EQ(Errors(), 0u);
}

TEST_F(GlDeviceTest, PointsHaveTheSizeTheirShaderSets)
{
    // Desktop GL ignored gl_PointSize, so a preset's thick dots were one pixel there and two in browsers.
    libprojectM::Renderer::Shader shader;
    shader.CompileProgram(Module("layout(location = 0) in vec2 position;\n"
                                 "void main() { gl_Position = vec4(position, 0.0, 1.0); gl_PointSize = 3.0; }\n",
                                 "out vec4 color;\n"
                                 "void main() { color = vec4(1.0); }\n",
                                 "", ""));
    const auto texture = CreateColorTexture();
    const auto target = CreateTarget(texture);
    const std::array<float, 2> center{1.0f / kWidth, 1.0f / kHeight}; // The middle of a pixel.
    Device::VertexInputDesc inputDesc;
    inputDesc.vertexBuffers[0] = m_device->CreateBuffer({Device::BufferKind::Vertex, sizeof(center), Device::BufferUsage::StaticDraw}, center.data());
    const auto input = m_device->CreateVertexInput(inputDesc);
    Device::PipelineDesc pipeline;
    pipeline.shader = shader.Handle();
    pipeline.topology = Device::PrimitiveType::Points;
    pipeline.vertexLayout.AddBuffer(0, 2, 2 * sizeof(float));

    auto& commands = m_device->Commands();
    commands.BeginRenderPass(ClearPass(target, {0.0f, 0.0f, 0.0f, 0.0f}));
    Device::SetPipeline(*m_device, pipeline);
    commands.SetVertexInput(input);
    commands.Draw(0, 1);
    commands.EndRenderPass();
    const auto pixels = ReadTarget(target);
    int lit = 0;
    for (size_t i = 0; i < pixels.size(); i += 4)
    {
        lit += pixels[i] != 0 ? 1 : 0;
    }
    EXPECT_EQ(lit, 9);

    EndFrame();
#ifndef USE_GLES
    EXPECT_FALSE(glIsEnabled(GL_PROGRAM_POINT_SIZE)) << "a host gets the default back";
#endif
    m_device->DestroyVertexInput(input);
    m_device->DestroyBuffer(inputDesc.vertexBuffers[0]);
    m_device->DestroyRenderTarget(target);
    m_device->DestroyTexture(texture);
    EXPECT_EQ(Errors(), 0u);
}
