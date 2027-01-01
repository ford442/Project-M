#include <Utils.hpp>

#include <gtest/gtest.h>

#include <limits>
#include <regex>
#include <string>

using libprojectM::Utils::ExpressionIsTrue;
using libprojectM::Utils::SaturatingToInt;

TEST(Utils, SaturatingToIntTruncatesInRange)
{
    EXPECT_EQ(SaturatingToInt(2.9, 0, 10), 2);
    EXPECT_EQ(SaturatingToInt(-2.9, -10, 10), -2);
    EXPECT_EQ(SaturatingToInt(0.0, 0, 10), 0);
}

TEST(Utils, SaturatingToIntClampsOutOfRange)
{
    EXPECT_EQ(SaturatingToInt(1e30, 3, 100), 100);
    EXPECT_EQ(SaturatingToInt(-1e30, 3, 100), 3);
    EXPECT_EQ(SaturatingToInt(std::numeric_limits<double>::infinity(), 0, 4), 4);
    EXPECT_EQ(SaturatingToInt(-std::numeric_limits<double>::infinity(), 0, 4), 0);

    constexpr int intMin = std::numeric_limits<int>::min();
    constexpr int intMax = std::numeric_limits<int>::max();
    EXPECT_EQ(SaturatingToInt(1e30, intMin, intMax), intMax);
    EXPECT_EQ(SaturatingToInt(-1e30, intMin, intMax), intMin);
}

TEST(Utils, SaturatingToIntMapsNanToLow)
{
    EXPECT_EQ(SaturatingToInt(std::numeric_limits<double>::quiet_NaN(), 3, 100), 3);
    EXPECT_EQ(SaturatingToInt(-std::numeric_limits<double>::quiet_NaN(), -7, 7), -7);
}

TEST(Utils, ExpressionIsTrueMatchesIntCastForFiniteValues)
{
    for (double value : {-2.5, -1.0, -0.999, 0.0, 0.5, 0.999, 1.0, 7.25})
    {
        EXPECT_EQ(ExpressionIsTrue(value), static_cast<int>(value) != 0) << value;
    }
    EXPECT_FALSE(ExpressionIsTrue(std::numeric_limits<double>::quiet_NaN()));
    EXPECT_TRUE(ExpressionIsTrue(std::numeric_limits<double>::infinity()));
    EXPECT_TRUE(ExpressionIsTrue(1e30));
}

using libprojectM::Utils::EraseRegexMatches;

TEST(Utils, EraseRegexMatches)
{
    std::string text = "sampler sampler_main;\n"
                       "float3 c = tex2D(sampler_main, uv).xyz;\n"
                       "sampler2D sampler_noise;\n";
    EraseRegexMatches(text, "sampler", std::regex("sampler(2D|3D|)(\\s+|\\().*"));
    EXPECT_EQ(text, "\nfloat3 c = tex2D(sampler_main, uv).xyz;\n\n");
}

TEST(Utils, EraseRegexMatchesFindsMatchCreatedByErase)
{
    // Erasing "sampler2D x;" leaves the first "sampler" followed by a line break, which matches too.
    std::string text = "samplersampler2D x;\n y";
    EraseRegexMatches(text, "sampler", std::regex("sampler(2D|3D|)(\\s+|\\().*"));
    EXPECT_EQ(text, "");
}
