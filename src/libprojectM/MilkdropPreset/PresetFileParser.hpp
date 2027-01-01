#pragma once

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace libprojectM {
namespace MilkdropPreset {

/**
 * @brief Milkdrop preset file parser
 *
 * Reads in the file as key/value pairs, where the key is either separated from the value by an equal sign or a space.
 * Lines not matching this pattern are simply ignored, e.g. the [preset00] INI section header.
 *
 * Sections are not told apart, like before the format had extensions, with one exception: the keys
 * under a <tt>[pm_ext]</tt> header (docs/MILK_PRESET_GUIDE.md "The [pm_ext] section") go to ExtensionSection(), never
 * to PresetValues(), so an extension key cannot shadow a preset key. Any other header, <tt>[preset00]</tt>
 * included, switches back to the preset's own keys.
 *
 * Values and code blocks can easily be accessed via the helper functions. It is also possible to access the parsed
 * map contents directly if required.
 */
class PresetFileParser
{
public:
    using ValueMap = std::map<std::string, std::string>; //!< A map with key/value pairs, each representing one line in the preset file.

    static constexpr size_t maxFileSize = 0x100000; //!< Maximum size of a preset file. Used for sanity checks.

    PresetFileParser();
    ~PresetFileParser();
    PresetFileParser(const PresetFileParser&) = delete;
    auto operator=(const PresetFileParser&) -> PresetFileParser& = delete;
    PresetFileParser(PresetFileParser&&) noexcept;
    auto operator=(PresetFileParser&&) noexcept -> PresetFileParser&;

    /**
     * @brief Reads the preset file into an internal map to prepare for parsing.
     * @return True if the file was parsed successfully, false if an error occurred or no line could be parsed.
     */
    [[nodiscard]] auto Read(const std::string& presetFile) -> bool;

    /**
     * @brief Reads the data stream into an internal map to prepare for parsing.
     * @return True if the stream was parsed successfully, false if an error occurred or no line could be parsed.
     */
    [[nodiscard]] auto Read(std::istream& presetStream) -> bool;

    /**
     * @brief Returns a block of code, ready for parsing or use in shader compilation.
     *
     * Shaders have a "`" prepended on each line. If a line starts with this character, it's stripped and a newline
     * character is added at the end of each line. Equations are returned as a single, long line.
     *
     * The function appends numbers to the prefix, starting with 1, and stops when a key is missing. This is following
     * Milkdrop's behaviour, so any gap in numbers will essentially cut off all code after the gap.
     *
     * Comments starting with // or \\\\ will be stripped until the end of each line in both equations and shader code.
     *
     * @param keyPrefix The key prefix for the code block to be returned.
     * @return The code that was parsed from the given prefix. Empty if no code was found.
     */
    [[nodiscard]] auto GetCode(const std::string& keyPrefix) const -> std::string;

    /**
     * @brief Returns an equation code block (per_frame_, per_pixel_, wave/shape init/per_frame/per_point)
     *        joined the way Milkdrop accepts it.
     *
     * Milkdrop treats the end of an equation line as a statement separator, so presets often leave out
     * the ';'. projectm-eval requires one, so a ';' is inserted right after the last code character of a
     * line when the line does not already end in one, does not end in an operator or open bracket, and
     * the next line holding code does not start with a continuing operator. The line count and every
     * column up to the insertion are unchanged, so compile errors still name the author's line and column.
     *
     * Long equations are wrapped at a fixed length, even inside a name, number or operator. Where the
     * break can't be between two statements, the two lines are joined into one instead.
     *
     * Shader code must use GetCode(): it is never touched.
     *
     * @param keyPrefix The key prefix for the code block to be returned.
     * @return The joined code, one line per key. Empty if no code was found.
     */
    [[nodiscard]] auto GetEquationCode(const std::string& keyPrefix) const -> std::string;

    /**
     * @brief Joins equation lines, adding ';' where a newline separates two statements (see GetEquationCode()).
     * @param lines The equation lines, without newlines.
     * @return The joined code, each line followed by a newline unless the break was inside a token.
     */
    [[nodiscard]] static auto JoinEquationLines(const std::vector<std::string>& lines) -> std::string;

    /**
     * @brief Returns the given key value as an integer.
     *
     * Returns the default value if no value can be parsed or the key doesn't exist.
     *
     * Any additional text after the number, e.g. a comment, is ignored.
     *
     * @param key The key to retrieve the value from.
     * @param defaultValue The default value to return if key is not found.
     * @return The converted value or the default value.
     */
    [[nodiscard]] auto GetInt(const std::string& key, int defaultValue) const -> int;

    /**
     * @brief Returns the given key value as a floating-point value.
     *
     * Returns the default value if no value can be parsed or the key doesn't exist.
     *
     * Any additional text after the number, e.g. a comment, is ignored.
     *
     * @param key The key to retrieve the value from.
     * @param defaultValue The default value to return if key is not found.
     * @return The converted value or the default value.
     */
    [[nodiscard]] auto GetFloat(const std::string& key, float defaultValue) const -> float;

    /**
     * @brief Returns the given key value as a boolean.
     *
     * Returns the default value if no value can be parsed or the key doesn't exist.
     *
     * Any additional text after the number, e.g. a comment, is ignored.
     *
     * @param key The key to retrieve the value from.
     * @param defaultValue The default value to return if key is not found.
     * @return True if the value is non-zero, false otherwise.
     */
    [[nodiscard]] auto GetBool(const std::string& key, bool defaultValue) const -> bool;

    /**
     * @brief Returns the given key value as a string.
     *
     * Returns the default value if no value can be parsed or the key doesn't exist.
     *
     * @param key The key to retrieve the value from.
     * @param defaultValue The default value to return if key is not found.
     * @return the string content of the key, or the default value.
     */
    [[nodiscard]] auto GetString(const std::string& key, const std::string& defaultValue) const -> std::string;

    /**
     * @brief Returns a reference to the internal value map.
     * @return A reference to the internal value map.
     */
    auto PresetValues() const -> const ValueMap&;

    /**
     * @brief Returns the directives of the preset's <tt>// pm:experimental</tt> header line.
     *
     * Experimental presets (presets/experimental/, docs/EXPERIMENTAL_PRESET_HOOKS.md) opt
     * into host features with a comment line such as
     * <tt>// pm:experimental depth=auto depth-texture=pm_depth_map</tt>. Milkdrop ignores the
     * line; this returns everything after <tt>pm:experimental</tt> on the first one, or an
     * empty string if the preset has none.
     *
     * @return The directive text, e.g. "depth=auto depth-texture=pm_depth_map".
     */
    auto ExperimentalDirectives() const -> const std::string&;

    /**
     * @brief Whether a comment line of the preset asks for 8-bit feedback: <tt>// feedback: 8bit</tt>.
     *
     * For presets whose look comes from rounding to 1/255 every frame (docs/PRESET_METADATA.md).
     * The first <tt>// feedback:</tt> line counts, and any other value leaves the choice to the engine.
     */
    [[nodiscard]] auto ByteFeedback() const -> bool;

    /**
     * @brief The keys of the preset's <tt>[pm_ext]</tt> section, as a parser of their own.
     *
     * Every getter works on it (GetInt(), GetCode(), ...). PresetExtensions::Read() turns it
     * into typed blocks.
     *
     * @return The section, or nullptr if the preset has no <tt>[pm_ext]</tt> header.
     */
    auto ExtensionSection() const -> const PresetFileParser*;

    static constexpr const char* ExtensionSectionName = "pm_ext"; //!< The section header, without brackets, lower case.

protected:
    /**
     * @brief Returns the raw values of <prefix>1, <prefix>2, ... up to the first missing index.
     */
    [[nodiscard]] auto GetCodeLines(const std::string& keyPrefix) const -> std::vector<std::string>;

    /**
     * @brief Parses a single line and stores the result in the value map.
     *
     * The function doesn't really care about invalid lines with random text or comments. The first "word"
     * is added as key to the map, but will not be used afterwards.
     *
     * @param line The line to parse.
     */
    void ParseLine(const std::string& line);

private:
    /**
     * @brief Converts the string to lower-case.
     * Only letters A-Z are converted to a-z by default.
     * @param str The original string.
     * @return The lower-case string.
     */
    static auto ToLower(std::string str) -> std::string;

    /**
     * @brief If @a line is an INI section header ("[name]", blanks allowed around it), its name in lower case.
     * @return True if it was a header.
     */
    static auto SectionHeader(const std::string& line, std::string& name) -> bool;

    ValueMap m_presetValues;                        //!< Map with preset keys and their value.
    std::optional<std::string> m_feedbackDirective; //!< The value of the first "// feedback:" line, if any.
    std::string m_experimentalDirectives;           //!< Text after the first "// pm:experimental", if any.
    std::unique_ptr<PresetFileParser> m_extension;  //!< The [pm_ext] section's keys, if the preset has one.
    bool m_inExtensionSection{false};               //!< The lines being read are under a [pm_ext] header.
};

} // namespace MilkdropPreset
} // namespace libprojectM
