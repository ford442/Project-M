#pragma once

#include <cctype>

// <cctype> functions take an int that must be EOF or fit an unsigned char. Source text is plain
// `char`, so a byte >= 0x80 is negative on the targets we build for, and passing it on is undefined:
// the MSVC debug CRT asserts on it ("c >= -1 && c <= 255"), which blocks a headless CI job, and
// preset shaders are untrusted input (the fuzzer's inputs carry such bytes). Use these instead.
inline bool IsSpaceChar(char c)
{
    return std::isspace(static_cast<unsigned char>(c)) != 0;
}

inline bool IsDigitChar(char c)
{
    return std::isdigit(static_cast<unsigned char>(c)) != 0;
}
