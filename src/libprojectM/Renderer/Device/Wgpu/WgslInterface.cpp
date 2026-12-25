#include "Renderer/Device/Wgpu/WgslInterface.hpp"

#include <cctype>
#include <cstdlib>

namespace libprojectM {
namespace Renderer {
namespace Device {
namespace Wgpu {

namespace {

auto IsWord(char character) -> bool
{
    return std::isalnum(static_cast<unsigned char>(character)) != 0 || character == '_';
}

auto StripComments(std::string_view source) -> std::string
{
    std::string code;
    code.reserve(source.size());
    for (size_t i = 0; i < source.size(); i++)
    {
        if (source.substr(i, 2) == "//")
        {
            i = source.find('\n', i);
            if (i == std::string_view::npos)
            {
                break;
            }
        }
        else if (source.substr(i, 2) == "/*")
        {
            const auto end = source.find("*/", i + 2);
            if (end == std::string_view::npos)
            {
                break;
            }
            i = end + 1;
            code += ' ';
            continue;
        }
        code += source[i];
    }
    return code;
}

/// Finds @a word as a whole word at or after @a from.
auto FindWord(const std::string& code, std::string_view word, size_t from) -> size_t
{
    auto at = code.find(word, from);
    while (at != std::string::npos)
    {
        const bool startsWord = at == 0 || !IsWord(code[at - 1]) || !IsWord(word.front());
        const auto end = at + word.size();
        if (startsWord && (end >= code.size() || !IsWord(code[end])))
        {
            return at;
        }
        at = code.find(word, at + 1);
    }
    return std::string::npos;
}

auto SkipBlanks(const std::string& code, size_t at) -> size_t
{
    while (at < code.size() && std::isspace(static_cast<unsigned char>(code[at])) != 0)
    {
        at++;
    }
    return at;
}

auto ReadWord(const std::string& code, size_t& at) -> std::string
{
    at = SkipBlanks(code, at);
    const auto start = at;
    while (at < code.size() && IsWord(code[at]))
    {
        at++;
    }
    return code.substr(start, at - start);
}

/// The number in `(n)` at @a at.
auto ReadArgument(const std::string& code, size_t at) -> uint32_t
{
    const auto open = code.find('(', at);
    return open == std::string::npos ? 0 : static_cast<uint32_t>(std::strtoul(code.c_str() + open + 1, nullptr, 10));
}

/// One past the bracket that closes the one at @a open.
auto MatchingEnd(const std::string& code, size_t open, char opening, char closing) -> size_t
{
    int depth = 0;
    for (size_t at = open; at < code.size(); at++)
    {
        depth += code[at] == opening ? 1 : code[at] == closing ? -1 : 0;
        if (depth == 0)
        {
            return at + 1;
        }
    }
    return code.size();
}

/// The @location()s in @a text, and in the struct types it names.
auto Locations(const std::string& code, const std::string& text) -> uint32_t
{
    uint32_t locations{};
    const auto collect = [&locations](const std::string& declarations) {
        for (auto at = declarations.find("@location"); at != std::string::npos; at = declarations.find("@location", at + 1))
        {
            const auto location = ReadArgument(declarations, at);
            locations |= location < 32 ? 1U << location : 0U;
        }
    };
    collect(text);
    for (auto at = FindWord(code, "struct", 0); at != std::string::npos; at = FindWord(code, "struct", at + 1))
    {
        size_t cursor = at + 6;
        const auto name = ReadWord(code, cursor);
        if (!name.empty() && FindWord(text, name, 0) != std::string::npos)
        {
            const auto open = code.find('{', cursor);
            if (open != std::string::npos)
            {
                collect(code.substr(open, MatchingEnd(code, open, '{', '}') - open));
            }
        }
    }
    return locations;
}

auto WithoutSuffix(const std::string& name) -> std::string
{
    return name.size() > 4 && (name.ends_with("_tex") || name.ends_with("_smp")) ? name.substr(0, name.size() - 4) : name;
}

} // anonymous namespace

auto ReadWgslInterface(std::string_view source, WgslStage stage) -> WgslInterface
{
    const auto code = StripComments(source);
    WgslInterface result;

    for (auto at = code.find("@group"); at != std::string::npos; at = code.find("@group", at + 1))
    {
        const auto end = code.find(';', at);
        const auto bindingAt = code.find("@binding", at);
        const auto variableAt = FindWord(code, "var", at);
        if (end == std::string::npos || bindingAt > end || variableAt > end)
        {
            continue;
        }
        WgslBinding binding;
        binding.group = ReadArgument(code, at);
        binding.binding = ReadArgument(code, bindingAt);
        size_t cursor = SkipBlanks(code, variableAt + 3);
        const bool addressSpace = cursor < code.size() && code[cursor] == '<';
        if (addressSpace)
        {
            cursor = code.find('>', cursor) + 1;
        }
        const auto name = ReadWord(code, cursor);
        cursor = code.find(':', cursor) + 1;
        const auto type = ReadWord(code, cursor);
        binding.name = name;
        if (type == "texture_2d" || type == "texture_3d" || type == "sampler")
        {
            binding.kind = type == "sampler" ? WgslBinding::Kind::Sampler
                                             : (type == "texture_3d" ? WgslBinding::Kind::Texture3D : WgslBinding::Kind::Texture2D);
            binding.name = WithoutSuffix(name);
        }
        result.bindings.push_back(std::move(binding));
    }

    const auto attribute = FindWord(code, stage == WgslStage::Vertex ? "@vertex" : "@fragment", 0);
    const auto function = attribute == std::string::npos ? std::string::npos : FindWord(code, "fn", attribute);
    if (function == std::string::npos)
    {
        return result;
    }
    size_t cursor = function + 2;
    result.entryPoint = ReadWord(code, cursor);
    result.expandsPoints = stage == WgslStage::Vertex && FindWord(code, PointsEntryPoint, 0) != std::string::npos;
    const auto open = code.find('(', cursor);
    if (open == std::string::npos)
    {
        return result;
    }
    const auto close = MatchingEnd(code, open, '(', ')');
    result.inputLocations = Locations(code, code.substr(open, close - open));
    const auto body = code.find('{', close);
    result.outputLocations = Locations(code, code.substr(close, body == std::string::npos ? std::string::npos : body - close));
    return result;
}

} // namespace Wgpu
} // namespace Device
} // namespace Renderer
} // namespace libprojectM
