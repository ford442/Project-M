#include "PresetFileParser.hpp"

#include <algorithm>
#include <fstream>
#include <locale>
#include <sstream>
#include <string_view>
#include <vector>

namespace libprojectM {
namespace MilkdropPreset {

PresetFileParser::PresetFileParser() = default;

PresetFileParser::~PresetFileParser() = default;

PresetFileParser::PresetFileParser(PresetFileParser&&) noexcept = default;

auto PresetFileParser::operator=(PresetFileParser&&) noexcept -> PresetFileParser& = default;

auto PresetFileParser::Read(const std::string& presetFile) -> bool
{
    std::ifstream presetStream(presetFile.c_str(), std::ios_base::in | std::ios_base::binary);
    return Read(presetStream);
}

auto PresetFileParser::Read(std::istream& presetStream) -> bool
{
    if (!presetStream.good())
    {
        return false;
    }

    presetStream.seekg(0, presetStream.end);
    auto fileSize = presetStream.tellg();
    presetStream.seekg(0, presetStream.beg);

    if (static_cast<size_t>(fileSize) > maxFileSize)
    {
        return false;
    }

    std::vector<char> presetFileContents(fileSize);
    presetStream.read(presetFileContents.data(), fileSize);

    if (presetStream.fail() || presetStream.bad())
    {
        return false;
    }

    size_t startPos{0}; //!< Starting position of current line
    size_t pos{0};      //!< Current read position

    auto parseLineIfDataAvailable = [this, &pos, &startPos, &presetFileContents]() {
        if (pos > startPos)
        {
            auto beg = presetFileContents.begin();
            std::string line(beg + static_cast<std::ptrdiff_t>(startPos), beg + static_cast<std::ptrdiff_t>(pos));
            ParseLine(line);
        }
    };

    while (pos < presetFileContents.size())
    {
        switch (presetFileContents[pos])
        {
            case '\r':
            case '\n':
                // EOL, skip over CRLF
                parseLineIfDataAvailable();
                startPos = pos + 1;
                break;

            case '\0':
                // Null char is not expected. Could be a random binary file.
                return false;
            default:
                break;
        }

        ++pos;
    }

    parseLineIfDataAvailable();

    // A file holding nothing but a [pm_ext] section is no preset.
    return !m_presetValues.empty();
}

auto PresetFileParser::GetCodeLines(const std::string& keyPrefix) const -> std::vector<std::string>
{
    auto lowerKey = ToLower(keyPrefix);

    std::vector<std::string> lines;
    std::string key(lowerKey.length() + 5, '\0'); //!< Allocate a string that can hold up to 5 digits.

    key.replace(0, lowerKey.length(), lowerKey);

    for (int index{1}; index <= 99999; ++index)
    {
        key.replace(lowerKey.length(), 5, std::to_string(index));
        auto it = m_presetValues.find(key);
        if (it == m_presetValues.end())
        {
            break;
        }
        lines.push_back(it->second);
    }

    return lines;
}

auto PresetFileParser::GetCode(const std::string& keyPrefix) const -> std::string
{
    std::string code;
    for (auto line : GetCodeLines(keyPrefix))
    {
        // Remove backtick char in shader code
        if (!line.empty() && line.at(0) == '`')
        {
            line.erase(0, 1);
        }
        code.append(line).push_back('\n');
    }

    return code;
}

auto PresetFileParser::GetEquationCode(const std::string& keyPrefix) const -> std::string
{
    auto lines = GetCodeLines(keyPrefix);
    for (auto& line : lines)
    {
        // Same as GetCode(): a leading backtick is dropped (some presets put one on equation lines too).
        if (!line.empty() && line.at(0) == '`')
        {
            line.erase(0, 1);
        }
    }
    return JoinEquationLines(lines);
}

namespace {

/**
 * @brief Scans one equation line for comments, carrying an open block comment across lines.
 * @param line The line.
 * @param inBlockComment In: a block comment is open at the line start. Out: one is open at its end.
 * @param firstCode Out: index of the first code character, or npos.
 * @param lastCode Out: index of the last code character, or npos.
 * @param depth In/out: open '(' and '[' count, carried across lines.
 */
void ScanEquationLine(const std::string& line, bool& inBlockComment, size_t& firstCode, size_t& lastCode, int& depth)
{
    firstCode = std::string::npos;
    lastCode = std::string::npos;
    for (size_t i = 0; i < line.size(); ++i)
    {
        char const chr = line[i];
        char const next = i + 1 < line.size() ? line[i + 1] : '\0';
        if (inBlockComment)
        {
            if (chr == '*' && next == '/')
            {
                inBlockComment = false;
                ++i;
            }
            continue;
        }
        if ((chr == '/' && next == '/') || (chr == '\\' && next == '\\'))
        {
            break;
        }
        if (chr == '/' && next == '*')
        {
            inBlockComment = true;
            ++i;
            continue;
        }
        if (chr == ' ' || chr == '\t' || chr == '\r')
        {
            continue;
        }
        if (chr == '(' || chr == '[')
        {
            ++depth;
        }
        else if ((chr == ')' || chr == ']') && depth > 0)
        {
            --depth;
        }
        if (firstCode == std::string::npos)
        {
            firstCode = i;
        }
        lastCode = i;
    }
}

/// A line ending in one of these continues on the next line (an unfinished expression).
auto EndsExpressionOpen(char chr) -> bool
{
    constexpr std::string_view open = ";(,+-*/%=&|^<>!?:{["; // a local constant, not a static: no writable global
    return open.find(chr) != std::string_view::npos;
}

/// A line starting with one of these continues the previous one. '-' and '!' are left out: they start statements too.
auto StartsContinuation(char chr) -> bool
{
    constexpr std::string_view cont = ")]},+*/%=&|^<>?:;";
    return cont.find(chr) != std::string_view::npos;
}

/// A character of an identifier or a number.
auto IsWordCharacter(char chr) -> bool
{
    return (chr >= 'a' && chr <= 'z') || (chr >= 'A' && chr <= 'Z') || (chr >= '0' && chr <= '9') || chr == '_' || chr == '.';
}

/// @a first and @a second are the two halves of an operator such as "==" or "+=".
auto IsSplitOperator(char first, char second) -> bool
{
    constexpr std::string_view beforeEqual = "=!<>+-*/%^&|";
    return (second == '=' && beforeEqual.find(first) != std::string_view::npos) ||
           (first == second && (first == '&' || first == '|'));
}

/// The line starts with a word that is neither assigned to nor called, which no statement with an effect does.
auto StartsMidExpression(const std::string& line) -> bool
{
    size_t pos{0};
    while (pos < line.size() && IsWordCharacter(line[pos]))
    {
        ++pos;
    }
    pos = line.find_first_not_of(" \t\r", pos);
    if (pos == std::string::npos || line[pos] == '(' || line[pos] == '[')
    {
        return false;
    }
    if (line[pos] == '=')
    {
        return pos + 1 < line.size() && line[pos + 1] == '=';
    }
    constexpr std::string_view compound = "+-*/%^&|";
    return !(compound.find(line[pos]) != std::string_view::npos && pos + 1 < line.size() && line[pos + 1] == '=');
}

/**
 * @brief Tells whether a line break is in the middle of a token.
 *
 * Milkdrop wraps equations at a fixed length and joins the lines without anything in between, so
 * "above(Treb,t" can be followed by "reb_Att)". Presets that put one statement on each line have
 * line breaks at the same places, so only breaks which can't be between two statements count.
 * @param line The line before the break, ending in code.
 * @param next The line after the break, starting with code.
 * @param depth Open '(' and '[' count at the break.
 */
auto SplitsToken(const std::string& line, const std::string& next, int depth) -> bool
{
    if (IsSplitOperator(line.back(), next.front()))
    {
        return true;
    }
    if (!IsWordCharacter(line.back()) || !IsWordCharacter(next.front()))
    {
        return false;
    }
    return depth > 0 || StartsMidExpression(next);
}

/// The longest start of @a text that is a decimal number, or an empty string.
auto NumberPrefix(const std::string& text) -> std::string
{
    auto const digits = [&text](size_t pos) {
        while (pos < text.size() && text[pos] >= '0' && text[pos] <= '9')
        {
            ++pos;
        }
        return pos;
    };
    auto const sign = [&text](size_t pos) {
        return pos < text.size() && (text[pos] == '+' || text[pos] == '-') ? pos + 1 : pos;
    };

    auto const start = text.find_first_not_of(" \t\r");
    if (start == std::string::npos)
    {
        return {};
    }
    auto const integer = sign(start);
    auto end = digits(integer);
    auto digitCount = end - integer;
    if (end < text.size() && text[end] == '.')
    {
        auto const fraction = digits(end + 1);
        digitCount += fraction - (end + 1);
        end = fraction;
    }
    if (digitCount == 0)
    {
        return {};
    }
    if (end < text.size() && (text[end] == 'e' || text[end] == 'E'))
    {
        auto const exponent = sign(end + 1);
        if (digits(exponent) > exponent)
        {
            end = digits(exponent);
        }
    }
    return text.substr(start, end - start);
}

} // namespace

auto PresetFileParser::JoinEquationLines(const std::vector<std::string>& lines) -> std::string
{
    struct LineInfo {
        size_t firstCode;
        size_t lastCode;
        int depthAtEnd;
    };

    std::vector<LineInfo> info(lines.size());
    bool inBlockComment{false};
    int depth{0};
    for (size_t i = 0; i < lines.size(); ++i)
    {
        ScanEquationLine(lines[i], inBlockComment, info[i].firstCode, info[i].lastCode, depth);
        info[i].depthAtEnd = depth;
    }

    std::string code;
    for (size_t i = 0; i < lines.size(); ++i)
    {
        const auto& line = lines[i];
        auto const last = info[i].lastCode;
        // Inside an open '(' or '[' the statement continues (e.g. an if() argument list over several lines).
        bool const breakInCode = i + 1 < lines.size() && last != std::string::npos && last + 1 == line.size() && info[i + 1].firstCode == 0;
        if (breakInCode && SplitsToken(line, lines[i + 1], info[i].depthAtEnd))
        {
            code.append(line);
            continue;
        }
        bool separate = last != std::string::npos && info[i].depthAtEnd == 0 && !EndsExpressionOpen(line[last]);
        if (separate)
        {
            // Only add a separator if a later line holds another statement.
            separate = false;
            for (size_t j = i + 1; j < lines.size(); ++j)
            {
                if (info[j].firstCode != std::string::npos)
                {
                    separate = !StartsContinuation(lines[j][info[j].firstCode]);
                    break;
                }
            }
        }

        if (separate)
        {
            // Insert right after the last code character: every column before it is unchanged,
            // and a trailing "// comment" cannot swallow the separator.
            code.append(line, 0, last + 1).push_back(';');
            code.append(line, last + 1, std::string::npos);
        }
        else
        {
            code.append(line);
        }
        code.push_back('\n');
    }

    return code;
}

auto PresetFileParser::GetInt(const std::string& key, int defaultValue) const -> int
{
    auto lowerKey = ToLower(key);
    if (m_presetValues.find(lowerKey) != m_presetValues.end())
    {
        try
        {
            return std::stoi(m_presetValues.at(lowerKey));
        }
        catch (std::logic_error&)
        {
            return defaultValue; // Not a number (or out of range): the default.
        }
    }

    return defaultValue;
}

auto PresetFileParser::GetFloat(const std::string& key, float defaultValue) const -> float
{
    auto lowerKey = ToLower(key);
    if (m_presetValues.find(lowerKey) != m_presetValues.end())
    {
        // Presets always use a decimal point. std::stof() would take the decimal separator of the
        // global C locale, which the host sets, and read "0.95" as 0 in a German one.
        const auto& text = m_presetValues.at(lowerKey);
        float value{};
        std::istringstream stream(NumberPrefix(text));
        stream.imbue(std::locale::classic());
        if (stream >> value)
        {
            return value;
        }
    }

    return defaultValue;
}

auto PresetFileParser::GetBool(const std::string& key, bool defaultValue) const -> bool
{
    return GetInt(key, static_cast<int>(defaultValue)) > 0;
}

auto PresetFileParser::GetString(const std::string& key, const std::string& defaultValue) const -> std::string
{
    auto lowerKey = ToLower(key);
    if (m_presetValues.find(lowerKey) != m_presetValues.end())
    {
        return m_presetValues.at(lowerKey);
    }

    return defaultValue;
}

const std::map<std::string, std::string>& PresetFileParser::PresetValues() const
{
    return m_presetValues;
}

auto PresetFileParser::ExperimentalDirectives() const -> const std::string&
{
    return m_experimentalDirectives;
}

auto PresetFileParser::ByteFeedback() const -> bool
{
    return m_feedbackDirective == "8bit";
}

auto PresetFileParser::ExtensionSection() const -> const PresetFileParser*
{
    return m_extension.get();
}

auto PresetFileParser::SectionHeader(const std::string& line, std::string& name) -> bool
{
    auto const first = line.find_first_not_of(" \t");
    auto const last = line.find_last_not_of(" \t");
    if (first == std::string::npos || line.at(first) != '[' || line.at(last) != ']' || last == first)
    {
        return false;
    }

    auto const nameFirst = line.find_first_not_of(" \t", first + 1);
    auto const nameLast = line.find_last_not_of(" \t", last - 1);
    if (nameFirst == std::string::npos || nameFirst >= last || nameLast <= first)
    {
        name.clear();
        return true; // "[]" or "[  ]": a header without a name.
    }
    name = ToLower(line.substr(nameFirst, nameLast - nameFirst + 1));
    return true;
}

void PresetFileParser::ParseLine(const std::string& line)
{
    // "// pm:experimental key=value ..." (the same shape projectm-experimental-bridge.js
    // matches). Recorded on the side; the line still goes through the generic parse below.
    if (m_experimentalDirectives.empty() && line.compare(0, 2, "//") == 0)
    {
        static const std::string marker = "pm:experimental";
        auto const markerPos = line.find_first_not_of(" \t", 2);
        auto const afterMarker = markerPos == std::string::npos ? markerPos : markerPos + marker.length();
        if (markerPos != std::string::npos && line.compare(markerPos, marker.length(), marker) == 0 &&
            afterMarker < line.length() && (line.at(afterMarker) == ' ' || line.at(afterMarker) == '\t'))
        {
            auto const first = line.find_first_not_of(" \t", afterMarker);
            if (first != std::string::npos)
            {
                m_experimentalDirectives = line.substr(first);
            }
        }
    }

    // "// feedback: 8bit", a header comment like the ones the preset manifest reads.
    if (!m_feedbackDirective && line.compare(0, 2, "//") == 0)
    {
        static const std::string marker = "feedback:";
        auto const markerPos = line.find_first_not_of(" \t", 2);
        if (markerPos != std::string::npos && line.compare(markerPos, marker.length(), marker) == 0)
        {
            auto const first = line.find_first_not_of(" \t", markerPos + marker.length());
            auto const last = line.find_last_not_of(" \t");
            m_feedbackDirective = first == std::string::npos ? std::string() : line.substr(first, last - first + 1);
        }
    }

    // Section headers only matter for [pm_ext]: every other one (Milkdrop's [preset00] too) puts
    // the keys after it into the preset's own map, as before sections were told apart.
    std::string section;
    if (SectionHeader(line, section))
    {
        m_inExtensionSection = section == ExtensionSectionName;
        if (m_inExtensionSection && !m_extension)
        {
            m_extension = std::make_unique<PresetFileParser>();
        }
        return;
    }
    if (m_inExtensionSection)
    {
        m_extension->ParseLine(line);
        return;
    }

    // Search for first delimiter, either space or equal
    auto varNameDelimiterPos = line.find_first_of(" =");

    if (varNameDelimiterPos == std::string::npos || varNameDelimiterPos == 0)
    {
        // Empty line, delimiter at start of line or no delimiter found, skip.
        return;
    }

    // Convert key to lower case, as INI functions are not case-sensitive.
    std::string varName(ToLower(std::string(line.begin(), line.begin() + static_cast<std::ptrdiff_t>(varNameDelimiterPos))));
    std::string value(line.begin() + static_cast<std::ptrdiff_t>(varNameDelimiterPos) + 1, line.end());

    // Only add first occurrence to mimic Milkdrop behaviour
    if (!varName.empty() && m_presetValues.find(varName) == m_presetValues.end())
    {
        m_presetValues.emplace(std::move(varName), std::move(value));
    }
}

auto PresetFileParser::ToLower(std::string str) -> std::string
{
    std::transform(str.begin(), str.end(), str.begin(),
                   [](unsigned char c) { return std::tolower(c); });

    return str;
}

} // namespace MilkdropPreset
} // namespace libprojectM
