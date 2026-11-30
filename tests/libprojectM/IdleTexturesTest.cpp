#include "Renderer/IdleTextures.hpp"

#include <gtest/gtest.h>

#include <cstdint>

namespace {

uint64_t HashBytes(const unsigned char* data, int size)
{
    uint64_t hash = UINT64_C(14695981039346656037);
    for (int i = 0; i < size; ++i)
    {
        hash = (hash ^ data[i]) * UINT64_C(1099511628211);
    }
    return hash;
}

TEST(IdleTextures, EmbeddedImageBytesAreUnchanged)
{
    using namespace libprojectM::Renderer;
    ASSERT_EQ(M_bytes, 27965);
    ASSERT_EQ(project_bytes, 39085);
    ASSERT_EQ(headphones_bytes, 22402);
    EXPECT_EQ(HashBytes(M_data, M_bytes), UINT64_C(0xb9b175a7f556c3ef));
    EXPECT_EQ(HashBytes(project_data, project_bytes), UINT64_C(0x2c3242ea7b04469a));
    EXPECT_EQ(HashBytes(headphones_data, headphones_bytes), UINT64_C(0xe48c2cb412f456c8));
}

} // namespace
