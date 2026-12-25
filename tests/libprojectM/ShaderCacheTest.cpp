// Shader program caching: the bounded cache for per-preset programs and the hash their keys
// are built from.
//
// The GPU per-pixel path (docs/GPU_PERPIXEL_EVAL.md) compiles one warp program per preset.
// Those go into the instance ShaderCache as evictable entries, so a long session does not
// keep every program it has ever built, and their keys hash the generated source with a
// 64-bit FNV-1a, because std::hash is 32 bits on wasm32.

#include "Renderer/ShaderCache.hpp"
#include "HeadlessGlContext.hpp"
#include "Renderer/OpenGL.h"
#include "Renderer/Shader.hpp"
#include "Renderer/ShaderPrelude.hpp"

#include <Utils.hpp>

#include <gtest/gtest.h>

#include <array>
#include <memory>
#include <string>

namespace {

using libprojectM::Renderer::Shader;
using libprojectM::Renderer::ShaderCache;
using libprojectM::Test::HeadlessGlContext;

constexpr const char* kVertexShader = R"(
layout(location = 0) in vec2 position;
void main()
{
    gl_Position = vec4(position, 0.0, 1.0);
}
)";

constexpr const char* kFragmentShader = R"(
out vec4 color;
void main()
{
    color = vec4(0.25, 0.5, 0.75, 1.0);
}
)";

auto MakeShader() -> std::shared_ptr<Shader>
{
    auto shader = std::make_shared<Shader>();
    shader->CompileProgram(std::string{libprojectM::Renderer::kShaderPrelude} + kVertexShader, std::string{libprojectM::Renderer::kShaderPrelude} + kFragmentShader);
    return shader;
}

} // namespace

TEST(Fnv1a64Test, MatchesTheReferenceVectors)
{
    // From the FNV reference test suite.
    EXPECT_EQ(libprojectM::Utils::Fnv1a64(""), 0xcbf29ce484222325ull);
    EXPECT_EQ(libprojectM::Utils::Fnv1a64("a"), 0xaf63dc4c8601ec8cull);
    EXPECT_EQ(libprojectM::Utils::Fnv1a64("foobar"), 0x85944171f73967e8ull);
}

class ShaderCacheTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        if (!HeadlessGlContext::IsAvailable())
        {
            GTEST_SKIP() << "Headless OpenGL context is unavailable on this platform.";
        }
        m_glContext = std::make_unique<HeadlessGlContext>();
        if (!m_glContext->Valid() || !m_glContext->InitializeGlad())
        {
            GTEST_SKIP() << "Failed to create headless OpenGL context for shader cache tests.";
        }
        while (glGetError() != GL_NO_ERROR)
        {
        }
    }

    void TearDown() override
    {
        if (m_glContext)
        {
            glUseProgram(0);
            EXPECT_EQ(glGetError(), static_cast<GLenum>(GL_NO_ERROR));
        }
    }

    std::unique_ptr<HeadlessGlContext> m_glContext;
};

TEST_F(ShaderCacheTest, EvictableEntriesAreBoundedLeastRecentlyUsedFirst)
{
    ShaderCache cache;
    cache.SetEvictableCapacity(3);

    const auto permanent = MakeShader();
    cache.Insert("built-in", permanent);

    cache.InsertEvictable("a", MakeShader());
    cache.InsertEvictable("b", MakeShader());
    cache.InsertEvictable("c", MakeShader());
    EXPECT_EQ(cache.EvictableCount(), 3u);

    // Using "a" makes "b" the least recently used one.
    EXPECT_NE(cache.Get("a"), nullptr);
    cache.InsertEvictable("d", MakeShader());

    EXPECT_EQ(cache.EvictableCount(), 3u);
    EXPECT_NE(cache.Get("a"), nullptr);
    EXPECT_EQ(cache.Get("b"), nullptr);
    EXPECT_NE(cache.Get("c"), nullptr);
    EXPECT_NE(cache.Get("d"), nullptr);

    // Permanent entries neither count against the capacity nor get evicted.
    cache.SetEvictableCapacity(0);
    EXPECT_EQ(cache.EvictableCount(), 0u);
    EXPECT_EQ(cache.Get("built-in"), permanent);
}

TEST_F(ShaderCacheTest, EvictionDropsOnlyTheCachesReference)
{
    ShaderCache cache;
    cache.SetEvictableCapacity(1);

    auto inUse = MakeShader();
    std::weak_ptr<Shader> unused = [&cache] {
        auto shader = MakeShader();
        cache.InsertEvictable("unused", shader);
        return std::weak_ptr<Shader>(shader);
    }();
    EXPECT_FALSE(unused.expired());

    // A preset still drawing with an evicted program keeps it alive...
    cache.InsertEvictable("in-use", inUse);
    EXPECT_TRUE(unused.expired()) << "an evicted program nobody holds must be deleted";

    cache.InsertEvictable("next", MakeShader());
    EXPECT_EQ(cache.Get("in-use"), nullptr);
    ASSERT_NE(inUse, nullptr);
    EXPECT_EQ(glIsProgram(inUse->Handle().id), static_cast<GLboolean>(GL_TRUE));
    glUseProgram(inUse->Handle().id);
    EXPECT_EQ(glGetError(), static_cast<GLenum>(GL_NO_ERROR)) << "...and it is still a valid program";
}

TEST_F(ShaderCacheTest, ReinsertingAKeyKeepsTheExistingEntry)
{
    ShaderCache cache;
    const auto first = MakeShader();
    cache.InsertEvictable("key", first);
    cache.InsertEvictable("key", MakeShader());
    EXPECT_EQ(cache.Get("key"), first);
    EXPECT_EQ(cache.EvictableCount(), 1u);

    cache.Remove("key");
    EXPECT_EQ(cache.Get("key"), nullptr);
    EXPECT_EQ(cache.EvictableCount(), 0u);
}
