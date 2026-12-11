// Float literals in generated shader code: String_FormatFloatLiteral() (vendor/hlslparser/src/Engine.cpp)
// and the GLSL generator's use of it. Both printers used to write six significant digits, so the
// constant a preset author wrote, 43758.5453 in a frac(sin(x) * 43758.5453) hash, reached the
// shader as 43758.5. The WGSL side is in WgslGeneratorTest.cpp.

#include <gtest/gtest.h>

#include <Engine.h>
#include <GLSLGenerator.h>
#include <HLSLParser.h>
#include <HLSLTree.h>

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <locale>
#include <sstream>
#include <string>
#include <vector>

namespace {

auto Literal(float value) -> std::string
{
    char buffer[64];
    const int length = M4::String_FormatFloatLiteral(buffer, sizeof(buffer), value);
    EXPECT_GE(length, 0) << value;
    EXPECT_EQ(length, length < 0 ? length : static_cast<int>(std::strlen(buffer)));
    return length < 0 ? std::string() : std::string(buffer);
}

/// Reads @a text the way a shader compiler does: in the C locale, as a float. std::strtof, not
/// operator>>(float&): libc++'s stream extraction sets failbit for subnormals and out-of-range
/// values (libstdc++'s does not), which made this test check iostream, not the printer. strtof
/// returns the correctly rounded value (a subnormal, or +-inf) and only reports ERANGE, which is
/// ignored: what is compared is the value, and the whole text must be consumed.
auto ReadFloat(const std::string& text) -> float
{
    char* end = nullptr;
    const float value = std::strtof(text.c_str(), &end);
    EXPECT_TRUE(end != nullptr && end != text.c_str() && *end == '\0') << text;
    return value;
}

/// The significant digits of a printed float: the mantissa without sign, point and leading zeros.
auto SignificantDigits(const std::string& text) -> size_t
{
    std::string mantissa = text.substr(0, text.find_first_of("eE"));
    std::string digits;
    for (const char c : mantissa)
    {
        if (c >= '0' && c <= '9')
        {
            digits += c;
        }
    }
    const auto first = digits.find_first_not_of('0');
    return first == std::string::npos ? 1 : digits.size() - first;
}

auto SixDigits(float value) -> std::string
{
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << value; // the default precision, which the printers used to use
    return stream.str();
}

auto Contains(const std::string& haystack, const std::string& needle) -> bool
{
    return haystack.find(needle) != std::string::npos;
}

/// A decimal separator of ',' and digit grouping, for the process-wide C++ locale.
struct CommaNumpunct : std::numpunct<char> {
    auto do_decimal_point() const -> char override { return ','; }
    auto do_thousands_sep() const -> char override { return '.'; }
    auto do_grouping() const -> std::string override { return "\3"; }
};

} // namespace

TEST(FloatLiteral, TheAuthorsConstantIsNotRoundedToSixDigits)
{
    const float constant = 43758.5453f;

    // Six digits read back as another float: that was the bug.
    EXPECT_EQ(SixDigits(constant), "43758.5");
    EXPECT_NE(ReadFloat("43758.5"), constant);

    // The fewest digits (six to nine) that give the float back: eight here.
    const auto text = Literal(constant);
    EXPECT_EQ(text, "43758.547");
    EXPECT_EQ(ReadFloat(text), constant);
}

TEST(FloatLiteral, ShortLiteralsKeepTheTextTheyAlwaysHad)
{
    // None of these is rounded by six digits, so a preset that only uses constants like these
    // generates the same shader text as before, down to the byte.
    EXPECT_EQ(Literal(0.0f), "0");
    EXPECT_EQ(Literal(1.0f), "1");
    EXPECT_EQ(Literal(-1.5f), "-1.5");
    EXPECT_EQ(Literal(0.5f), "0.5");
    EXPECT_EQ(Literal(0.1f), "0.1"); // not 0.100000001
    EXPECT_EQ(Literal(0.3f), "0.3");
    EXPECT_EQ(Literal(2.5f), "2.5");
    EXPECT_EQ(Literal(100.0f), "100");
    EXPECT_EQ(Literal(123456.0f), "123456");
    EXPECT_EQ(Literal(0.001f), "0.001");
    EXPECT_EQ(Literal(1e-5f), "1e-05");
    EXPECT_EQ(Literal(1e20f), "1e+20"); // finite, and short
}

TEST(FloatLiteral, NeedsAtMostNineDigitsAndAlwaysReadsBackExactly)
{
    // Every float, whatever its bit pattern. The ends of the range first.
    std::vector<float> values = {std::numeric_limits<float>::max(),
                                 std::numeric_limits<float>::lowest(),
                                 std::numeric_limits<float>::min(),
                                 std::numeric_limits<float>::denorm_min(),
                                 std::numeric_limits<float>::epsilon(),
                                 16777216.0f,
                                 16777218.0f,
                                 0.123456789f,
                                 -0.0f};
    uint32_t state = 0x9e3779b9u;
    while (values.size() < 40000)
    {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        float value;
        std::memcpy(&value, &state, sizeof(value));
        if (std::isfinite(value))
        {
            values.push_back(value);
        }
    }

    for (const float value : values)
    {
        const auto text = Literal(value);
        ASSERT_FALSE(text.empty()) << value;
        EXPECT_LE(SignificantDigits(text), 9u) << text;
        // Bit-exact, including the sign of zero and the denormals.
        EXPECT_EQ(std::signbit(ReadFloat(text)), std::signbit(value)) << text;
        EXPECT_EQ(ReadFloat(text), value) << text;
        EXPECT_EQ(text.find_first_of(",_ "), std::string::npos) << text;

        // A float that six digits get right prints as it always did; one they get wrong, with more.
        const auto six = SixDigits(value);
        if (ReadFloat(six) == value)
        {
            EXPECT_EQ(text, six);
        }
        else
        {
            EXPECT_GT(SignificantDigits(text), 6u) << text;
        }
    }
}

TEST(FloatLiteral, ClassicLocaleWhateverTheProcessUses)
{
    struct RestoreLocale {
        std::locale previous = std::locale::global(std::locale(std::locale::classic(), new CommaNumpunct));
        ~RestoreLocale() { std::locale::global(previous); }
    } restore;

    // A stream that takes the global locale writes "43.758,547" here.
    EXPECT_EQ(Literal(43758.5453f), "43758.547");
    EXPECT_EQ(Literal(1234567.0f), "1234567");
    EXPECT_EQ(Literal(0.5f), "0.5");
}

TEST(FloatLiteral, NonFiniteAndTooLongHaveNoLiteral)
{
    char buffer[64];
    EXPECT_EQ(M4::String_FormatFloatLiteral(buffer, sizeof(buffer), std::numeric_limits<float>::infinity()), -1);
    EXPECT_EQ(M4::String_FormatFloatLiteral(buffer, sizeof(buffer), -std::numeric_limits<float>::infinity()), -1);
    EXPECT_EQ(M4::String_FormatFloatLiteral(buffer, sizeof(buffer), std::numeric_limits<float>::quiet_NaN()), -1);
    EXPECT_EQ(M4::String_FormatFloat(buffer, sizeof(buffer), std::numeric_limits<float>::infinity()), -1);

    // "0.1" needs four bytes with its terminator.
    EXPECT_EQ(M4::String_FormatFloatLiteral(buffer, 4, 0.1f), 3);
    EXPECT_EQ(M4::String_FormatFloatLiteral(buffer, 3, 0.1f), -1);
}

TEST(FloatLiteral, FormatFloatWrapsTheLiteralInAConstructor)
{
    char buffer[64];
    ASSERT_GT(M4::String_FormatFloat(buffer, sizeof(buffer), 43758.5453f), 0);
    EXPECT_STREQ(buffer, "float(43758.547)");
    ASSERT_GT(M4::String_FormatFloat(buffer, sizeof(buffer), 1.0f), 0);
    EXPECT_STREQ(buffer, "float(1)");
}

namespace {

/// Generates GLSL for "float4 PS()" with the given statements; empty if parsing or generating failed.
auto GenerateGlsl(const std::string& statements, M4::GLSLGenerator::Version version = M4::GLSLGenerator::Version_330) -> std::string
{
    M4::Allocator allocator;
    M4::HLSLTree tree{&allocator};
    M4::HLSLParser parser{&allocator, &tree};
    const std::string source = "float4 PS(float4 position : TEXCOORD0) : COLOR0 { " + statements + " }";
    if (!parser.Parse("literals.hlsl", source.c_str(), source.size()))
    {
        return {};
    }
    M4::GLSLGenerator generator;
    if (!generator.Generate(&tree, M4::GLSLGenerator::Target_FragmentShader, version, "PS"))
    {
        return {};
    }
    return generator.GetResult();
}

} // namespace

TEST(GlslFloatLiteral, PrintsTheAuthorsConstant)
{
    const auto glsl = GenerateGlsl("float a = 43758.5453; float b = 0.1; float c = 1.0; float d = 1e20;"
                                   "return float4(a, b, c, d);");
    ASSERT_FALSE(glsl.empty());
    EXPECT_TRUE(Contains(glsl, "float(43758.547)")) << glsl;
    EXPECT_FALSE(Contains(glsl, "float(43758.5)")) << glsl;
    EXPECT_TRUE(Contains(glsl, "float(0.1)")) << glsl;
    EXPECT_TRUE(Contains(glsl, "float(1)")) << glsl;
    EXPECT_TRUE(Contains(glsl, "float(1e+20)")) << glsl;
}

TEST(GlslFloatLiteral, SameDigitsOnEveryTarget)
{
    for (const auto version : {M4::GLSLGenerator::Version_330, M4::GLSLGenerator::Version_300_ES, M4::GLSLGenerator::Version_120})
    {
        const auto glsl = GenerateGlsl("return float4(43758.5453, 0.25, 0.1, 3);", version);
        ASSERT_FALSE(glsl.empty()) << version;
        EXPECT_TRUE(Contains(glsl, "float(43758.547)")) << glsl;
    }
}

TEST(GlslFloatLiteral, ALiteralThatOverflowsAFloatIsAnErrorNotInf)
{
    // 1e40 is infinity as a float. GLSL has no literal for it, so the printer used to write
    // "float(inf)" and leave the error to the driver.
    EXPECT_TRUE(GenerateGlsl("float a = 1e40; return float4(a, 0, 0, 1);").empty());
    // Just inside the range is fine.
    EXPECT_FALSE(GenerateGlsl("float a = 3e38; return float4(a, 0, 0, 1);").empty());
}
