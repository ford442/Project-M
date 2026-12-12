/**
 * @file HostKitTestSupport.hpp
 * @brief A GL context, an RGBA8 framebuffer and a projectM instance, as a host would set them up.
 */
#pragma once

#include "HeadlessGlContext.hpp"

#ifdef USE_GLES
#include <glad/gles2.h>
#else
#include <glad/gl.h>
#endif

#include <projectM-4/projectM.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace HostKitTest {

/// An RGBA8 texture-backed framebuffer on the current context.
class Framebuffer
{
public:
    Framebuffer(int width, int height)
        : m_width(width)
        , m_height(height)
    {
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
        glBindFramebuffer(GL_FRAMEBUFFER, m_framebuffer);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadPixels(0, 0, m_width, m_height, GL_RGBA, GL_UNSIGNED_BYTE, bottomUp.data());
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        std::vector<uint8_t> topDown(bottomUp.size());
        for (int row = 0; row < m_height; row++)
        {
            std::copy_n(bottomUp.begin() + static_cast<std::ptrdiff_t>(static_cast<size_t>(row) * stride), stride,
                        topDown.begin() + static_cast<std::ptrdiff_t>(static_cast<size_t>(m_height - 1 - row) * stride));
        }
        return topDown;
    }

private:
    int m_width;
    int m_height;
    GLuint m_texture{0};
    GLuint m_framebuffer{0};
};

/// A seeded instance with an audio-reactive test preset; NULL if projectM cannot run here.
inline auto CreateInstance(int width, int height, uint32_t seed) -> projectm_handle
{
    auto* instance = projectm_create();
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
