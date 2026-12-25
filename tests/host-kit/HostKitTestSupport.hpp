/**
 * @file HostKitTestSupport.hpp
 * @brief A graphics context, an RGBA8 framebuffer and a projectM instance, as a host would set them up.
 */
#pragma once

#include "HeadlessGlContext.hpp"

#ifdef USE_GLES
#include <glad/gles2.h>
#else
#include <glad/gl.h>
#endif

#include <projectM-4/projectM.h>
#ifdef PROJECTM_WEBGPU
#include <projectM-4/render_webgpu.h>
#endif

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace HostKitTest {

/**
 * @brief What a host renders with: a headless GL context, or with PROJECTM_TEST_DEVICE=wgpu
 *        (ENABLE_WEBGPU builds) a projectM WebGPU context.
 */
class GraphicsContext
{
public:
    GraphicsContext()
    {
#ifdef PROJECTM_WEBGPU
        if (IsWebGpu())
        {
            m_webGpu = projectm_webgpu_context_create(nullptr, nullptr);
            EXPECT_NE(m_webGpu, nullptr) << "PROJECTM_TEST_DEVICE=wgpu, but there is no WebGPU device";
            return;
        }
#endif
        EXPECT_FALSE(IsWebGpu()) << "PROJECTM_TEST_DEVICE=wgpu needs an ENABLE_WEBGPU build";
        if (libprojectM::Test::HeadlessGlContext::IsAvailable())
        {
            m_gl = std::make_unique<libprojectM::Test::HeadlessGlContext>();
        }
    }

    ~GraphicsContext()
    {
#ifdef PROJECTM_WEBGPU
        projectm_webgpu_context_destroy(m_webGpu);
#endif
    }

    GraphicsContext(const GraphicsContext&) = delete;
    auto operator=(const GraphicsContext&) -> GraphicsContext& = delete;

    static auto IsWebGpu() -> bool
    {
        const char* const name = std::getenv("PROJECTM_TEST_DEVICE");
        return name != nullptr && std::strcmp(name, "wgpu") == 0;
    }

    /// Whether there is a context to render with; if not, skip the test.
    auto Valid() -> bool
    {
#ifdef PROJECTM_WEBGPU
        if (m_webGpu != nullptr)
        {
            return true;
        }
#endif
        return m_gl != nullptr && m_gl->Valid() && m_gl->InitializeGlad();
    }

    /// Makes a GL context current on this thread. A WebGPU context has no thread.
    auto MakeCurrent() -> bool
    {
        return m_gl == nullptr || m_gl->MakeCurrent();
    }

    void ReleaseCurrent()
    {
        if (m_gl != nullptr)
        {
            m_gl->ReleaseCurrent();
        }
    }

    /// A seeded instance with an audio-reactive test preset; NULL if projectM cannot run here.
    auto CreateInstance(int width, int height, uint32_t seed) -> projectm_handle
    {
#ifdef PROJECTM_WEBGPU
        auto* instance = m_webGpu != nullptr ? projectm_create_webgpu(m_webGpu) : projectm_create();
#else
        auto* instance = projectm_create();
#endif
        if (instance == nullptr)
        {
            return nullptr;
        }
        projectm_set_seed(instance, seed);
        projectm_set_window_size(instance, static_cast<size_t>(width), static_cast<size_t>(height));
        projectm_set_preset_duration(instance, 3600.0);
        projectm_load_preset_file(instance, (std::string(PROJECTM_PRESET_TESTS_DIR) + "/300-beatdetect-bassmidtreb.milk").c_str(), false);
        return instance;
    }

private:
    friend class Framebuffer;

    std::unique_ptr<libprojectM::Test::HeadlessGlContext> m_gl;
#ifdef PROJECTM_WEBGPU
    projectm_webgpu_context_handle m_webGpu{nullptr};
#endif
};

/// An RGBA8 image to render into, on the current context.
class Framebuffer
{
public:
    Framebuffer(GraphicsContext& context, int width, int height)
        : m_width(width)
        , m_height(height)
    {
#ifdef PROJECTM_WEBGPU
        m_webGpu = context.m_webGpu;
        if (m_webGpu != nullptr)
        {
            m_framebuffer = projectm_webgpu_target_create(m_webGpu, static_cast<uint32_t>(width), static_cast<uint32_t>(height));
            return;
        }
#else
        (void) context;
#endif
        glGenTextures(1, &m_texture);
        glBindTexture(GL_TEXTURE_2D, m_texture);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glGenFramebuffers(1, &m_framebuffer);
        glBindFramebuffer(GL_FRAMEBUFFER, m_framebuffer);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_texture, 0);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
    }

    ~Framebuffer()
    {
#ifdef PROJECTM_WEBGPU
        if (m_webGpu != nullptr)
        {
            projectm_webgpu_target_destroy(m_webGpu, m_framebuffer);
            return;
        }
#endif
        glDeleteFramebuffers(1, &m_framebuffer);
        glDeleteTextures(1, &m_texture);
    }

    Framebuffer(const Framebuffer&) = delete;
    auto operator=(const Framebuffer&) -> Framebuffer& = delete;

    auto Id() const -> uint32_t
    {
        return m_framebuffer;
    }

    /// A synchronous read, top row first, for comparison.
    auto ReadTopDown() const -> std::vector<uint8_t>
    {
        const size_t stride = static_cast<size_t>(m_width) * 4;
        std::vector<uint8_t> bottomUp(stride * static_cast<size_t>(m_height));
        ReadBottomUp(bottomUp);
        std::vector<uint8_t> topDown(bottomUp.size());
        for (int row = 0; row < m_height; row++)
        {
            std::copy_n(bottomUp.begin() + static_cast<std::ptrdiff_t>(static_cast<size_t>(row) * stride), stride,
                        topDown.begin() + static_cast<std::ptrdiff_t>(static_cast<size_t>(m_height - 1 - row) * stride));
        }
        return topDown;
    }

private:
    void ReadBottomUp(std::vector<uint8_t>& pixels) const
    {
#ifdef PROJECTM_WEBGPU
        if (m_webGpu != nullptr)
        {
            EXPECT_TRUE(projectm_webgpu_target_read(m_webGpu, m_framebuffer, pixels.data(), pixels.size()));
            return;
        }
#endif
        glBindFramebuffer(GL_FRAMEBUFFER, m_framebuffer);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadPixels(0, 0, m_width, m_height, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
    }

    int m_width;
    int m_height;
    GLuint m_texture{0};
    GLuint m_framebuffer{0};
#ifdef PROJECTM_WEBGPU
    projectm_webgpu_context_handle m_webGpu{nullptr};
#endif
};

/// FNV-1a, to compare frames compactly.
inline auto Hash(const uint8_t* data, size_t bytes) -> uint64_t
{
    uint64_t hash = 1469598103934665603ULL;
    for (size_t i = 0; i < bytes; i++)
    {
        hash = (hash ^ data[i]) * 1099511628211ULL;
    }
    return hash;
}

} // namespace HostKitTest
