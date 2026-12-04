#include <gtest/gtest.h>

#include <MilkdropPreset/PresetFileParser.hpp>

#include <projectm-eval.h>

#include <string>
#include <vector>

static constexpr auto fileParserTestDataPath{ PROJECTM_TEST_DATA_DIR "/PresetFileParser/" };

using libprojectM::MilkdropPreset::PresetFileParser;

/**
 * Class to make protected function accessible to tests.
 */
class PresetFileParserMock : public PresetFileParser
{
public:
};

TEST(PresetFileParser, ReadEmptyFile)
{
    PresetFileParser parser;
    ASSERT_FALSE(parser.Read(std::string(fileParserTestDataPath) + "parser-empty.milk"));
}

TEST(PresetFileParser, ReadFileWithNullByte)
{
    PresetFileParser parser;
    ASSERT_FALSE(parser.Read(std::string(fileParserTestDataPath) + "parser-nullbyte.milk"));
}

TEST(PresetFileParser, ReadSimpleFile)
{
    PresetFileParser parser;
    ASSERT_TRUE(parser.Read(std::string(fileParserTestDataPath) + "parser-simple.milk"));
}

TEST(PresetFileParser, GetRawPresetValues)
{
    PresetFileParser parser;
    ASSERT_TRUE(parser.Read(std::string(fileParserTestDataPath) + "parser-simple.milk"));

    const auto& values = parser.PresetValues();

    EXPECT_FALSE(values.empty());
}

TEST(PresetFileParser, EmptyValue)
{
    PresetFileParser parser;
    ASSERT_TRUE(parser.Read(std::string(fileParserTestDataPath) + "parser-simple.milk"));

    const auto& values = parser.PresetValues();

    // Lines with empty values should be stored as such
    ASSERT_FALSE(values.find("empty_value") == values.end());
    EXPECT_EQ(values.at("empty_value"), "");
}

TEST(PresetFileParser, ValueWithSpaceDelimiter)
{
    PresetFileParser parser;
    ASSERT_TRUE(parser.Read(std::string(fileParserTestDataPath) + "parser-simple.milk"));

    const auto& values = parser.PresetValues();

    ASSERT_TRUE(values.find("value_with_space") != values.end());
    EXPECT_EQ(values.at("value_with_space"), "123");
}

TEST(PresetFileParser, EmptyKey)
{
    PresetFileParser parser;
    ASSERT_TRUE(parser.Read(std::string(fileParserTestDataPath) + "parser-simple.milk"));

    const auto& values = parser.PresetValues();

    // Lines with empty key should be ignored
    EXPECT_TRUE(values.find("empty_key") == values.end());
}

TEST(PresetFileParser, ReadFileWithRepeatedKey)
{
    PresetFileParser parser;
    ASSERT_TRUE(parser.Read(std::string(fileParserTestDataPath) + "parser-repeatedkey.milk"));

    const auto& values = parser.PresetValues();

    ASSERT_TRUE(values.find("warp") != values.end());
    EXPECT_EQ(values.at("warp"), "0");
}

TEST(PresetFileParser, GetCode)
{
    PresetFileParser parser;
    ASSERT_TRUE(parser.Read(std::string(fileParserTestDataPath) + "parser-code.milk"));

    auto code = parser.GetCode("per_frame_");
    EXPECT_EQ(code, "r=1.0;\ng=1.0;\n\nb=1.0;\n");
}

TEST(PresetFileParser, GetCodeWithGap)
{
    PresetFileParser parser;
    ASSERT_TRUE(parser.Read(std::string(fileParserTestDataPath) + "parser-code.milk"));

    auto code = parser.GetCode("per_frame_gap_");
    EXPECT_EQ(code, "r=1.0;\ng=1.0;\n");
}

TEST(PresetFileParser, GetCodeWithRepeatedLine)
{
    PresetFileParser parser;
    ASSERT_TRUE(parser.Read(std::string(fileParserTestDataPath) + "parser-code.milk"));

    auto code = parser.GetCode("per_frame_repeat_");
    EXPECT_EQ(code, "r=1.0;\ng=1.0;\nb=1.0;\n");
}

TEST(PresetFileParser, GetCodeMultilineComment)
{
    PresetFileParser parser;
    ASSERT_TRUE(parser.Read(std::string(fileParserTestDataPath) + "parser-code.milk"));

    auto code = parser.GetCode("multiline_comment_");
    EXPECT_EQ(code, "r = 1.0; /* Comment...\ng = 1.0;\n... ends here */b = 1.0;\n");
}

TEST(PresetFileParser, GetCodeShaderSyntax)
{
    PresetFileParser parser;
    ASSERT_TRUE(parser.Read(std::string(fileParserTestDataPath) + "parser-code.milk"));

    auto code = parser.GetCode("warp_");
    EXPECT_EQ(code, "r=1.0;\ng=1.0;\nb=1.0;\n");
}

namespace {

/// Compiles code with projectm-eval. Returns "" on success, else "message (Lline Ccol)".
auto CompileEquation(const std::string& code) -> std::string
{
    auto* context = projectm_eval_context_create(nullptr, nullptr);
    auto* handle = projectm_eval_code_compile(context, code.c_str());
    std::string result;
    if (handle == nullptr)
    {
        int line{};
        int column{};
        const char* message = projectm_eval_get_error(context, &line, &column);
        result = std::string(message != nullptr ? message : "?") + " (L" + std::to_string(line) + " C" + std::to_string(column) + ")";
    }
    else
    {
        projectm_eval_code_destroy(handle);
    }
    projectm_eval_context_destroy(context);
    return result;
}

} // namespace

TEST(PresetFileParser, GetEquationCodeAddsMissingSeparators)
{
    PresetFileParser parser;
    ASSERT_TRUE(parser.Read(std::string(fileParserTestDataPath) + "parser-code.milk"));

    auto code = parser.GetEquationCode("nosemi_");
    EXPECT_EQ(code, "r=1.0;\n"
                    "g=1.0;\n"
                    "b=sin(time); // comment\n"
                    "\n"
                    "a=(1 +\n"
                    "2);\n"
                    "q1=3\n"
                    "+4;\n"
                    "q2=5; /* open\n"
                    "still comment */ q3=6;\n"
                    "x=7;\n"
                    "y=if(x, 1 + 2\n"
                    "   - 3,\n"
                    "   4)\n");
    EXPECT_EQ(CompileEquation(code), "");
    EXPECT_NE(CompileEquation(parser.GetCode("nosemi_")), "") << "the raw join is what projectm-eval rejects";
}

TEST(PresetFileParser, GetEquationCodeKeepsSemicolonCode)
{
    PresetFileParser parser;
    ASSERT_TRUE(parser.Read(std::string(fileParserTestDataPath) + "parser-code.milk"));

    for (const char* prefix : {"per_frame_", "per_frame_gap_", "per_frame_repeat_", "per_frame_trim_", "multiline_comment_"})
    {
        EXPECT_EQ(parser.GetEquationCode(prefix), parser.GetCode(prefix)) << prefix;
    }
}

TEST(PresetFileParser, GetEquationCodeErrorNamesAuthorLine)
{
    PresetFileParser parser;
    ASSERT_TRUE(parser.Read(std::string(fileParserTestDataPath) + "parser-code.milk"));

    auto code = parser.GetEquationCode("nosemi_error_");
    EXPECT_EQ(code, "r=1.0;\ng=1.0;\nb=)1.0\n");
    auto error = CompileEquation(code);
    EXPECT_NE(error.find("(L3 C"), std::string::npos) << error;
}

TEST(PresetFileParser, GetCodeShaderWithoutSemicolonsUnchanged)
{
    PresetFileParser parser;
    ASSERT_TRUE(parser.Read(std::string(fileParserTestDataPath) + "parser-code.milk"));

    EXPECT_EQ(parser.GetCode("warp_nosemi_"), "shader_body\n{\n  ret = 1\n}\n");
}

/// Every equation block of a preset compiles once joined (the blocks PresetState reads).
static void ExpectEquationsCompile(const std::string& path)
{
    PresetFileParser parser;
    ASSERT_TRUE(parser.Read(path)) << path;

    std::vector<std::string> prefixes{"per_frame_init_", "per_frame_", "per_pixel_"};
    for (int i = 0; i < 4; ++i)
    {
        const auto wave = "wave_" + std::to_string(i) + "_";
        const auto shape = "shape_" + std::to_string(i) + "_";
        prefixes.insert(prefixes.end(), {wave + "init", wave + "per_frame", wave + "per_point", shape + "init", shape + "per_frame"});
    }
    for (const auto& prefix : prefixes)
    {
        const auto code = parser.GetEquationCode(prefix);
        EXPECT_EQ(CompileEquation(code), "") << path << " " << prefix << ":\n"
                                             << code;
    }
}

TEST(PresetFileParser, EquationsWithoutSemicolonsCompile)
{
    ExpectEquationsCompile(std::string(fileParserTestDataPath) + "parser-nosemi-preset.milk");
    // These failed in PerFrameContext ("unexpected VAR") before equation lines were joined like Milkdrop.
    for (const char* name : {"milk013.milk", "milk014.milk", "milk015.milk"})
    {
        ExpectEquationsCompile(std::string(PROJECTM_CUSTOM_MILK_FIXED_DIR "/") + name);
    }
}

TEST(PresetFileParser, GetIntValid)
{
    PresetFileParser parser;
    ASSERT_TRUE(parser.Read(std::string(fileParserTestDataPath) + "parser-valueconversion.milk"));

    EXPECT_EQ(parser.GetInt("nVideoEchoOrientation", 0), 3);
}

TEST(PresetFileParser, GetIntInvalid)
{
    PresetFileParser parser;
    ASSERT_TRUE(parser.Read(std::string(fileParserTestDataPath) + "parser-valueconversion.milk"));

    EXPECT_EQ(parser.GetInt("nSomeWeirdStuff", 123), 123);
}

TEST(PresetFileParser, GetIntDefault)
{
    PresetFileParser parser;
    ASSERT_TRUE(parser.Read(std::string(fileParserTestDataPath) + "parser-valueconversion.milk"));

    EXPECT_EQ(parser.GetInt("RandomKey", 123), 123);
}

TEST(PresetFileParser, GetFloatValid)
{
    PresetFileParser parser;
    ASSERT_TRUE(parser.Read(std::string(fileParserTestDataPath) + "parser-valueconversion.milk"));

    EXPECT_FLOAT_EQ(parser.GetFloat("fVideoEchoAlpha", 0), 0.5f);
}

TEST(PresetFileParser, GetFloatInvalid)
{
    PresetFileParser parser;
    ASSERT_TRUE(parser.Read(std::string(fileParserTestDataPath) + "parser-valueconversion.milk"));

    EXPECT_FLOAT_EQ(parser.GetFloat("fSomeWeirdStuff", 123.0f), 123.0f);
}

TEST(PresetFileParser, GetFloatDefault)
{
    PresetFileParser parser;
    ASSERT_TRUE(parser.Read(std::string(fileParserTestDataPath) + "parser-valueconversion.milk"));

    EXPECT_FLOAT_EQ(parser.GetFloat("RandomKey", 123.0f), 123.0f);
}

TEST(PresetFileParser, GetBooleanValid)
{
    PresetFileParser parser;
    ASSERT_TRUE(parser.Read(std::string(fileParserTestDataPath) + "parser-valueconversion.milk"));

    EXPECT_EQ(parser.GetBool("bAdditiveWaves", false), true);
}

TEST(PresetFileParser, GetBooleanInvalid)
{
    PresetFileParser parser;
    ASSERT_TRUE(parser.Read(std::string(fileParserTestDataPath) + "parser-valueconversion.milk"));

    EXPECT_EQ(parser.GetBool("bSomeWeirdStuff", true), true);
}

TEST(PresetFileParser, GetBooleanDefault)
{
    PresetFileParser parser;
    ASSERT_TRUE(parser.Read(std::string(fileParserTestDataPath) + "parser-valueconversion.milk"));

    EXPECT_EQ(parser.GetBool("RandomKey", true), true);
}
