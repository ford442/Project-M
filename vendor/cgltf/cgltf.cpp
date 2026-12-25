// The implementation of cgltf.h, see README.md.

#include <cmath>

namespace {

/// atof() with '.' as the decimal separator in every locale. JSON numbers only.
double ParseJsonNumber(const char* text)
{
    const auto isDigit = [](char character) { return character >= '0' && character <= '9'; };
    const bool negative = *text == '-';
    if (negative || *text == '+')
    {
        text++;
    }

    double mantissa = 0.0;
    int exponent = 0;
    for (; isDigit(*text); text++)
    {
        mantissa = mantissa * 10.0 + (*text - '0');
    }
    if (*text == '.')
    {
        for (text++; isDigit(*text); text++)
        {
            mantissa = mantissa * 10.0 + (*text - '0');
            exponent--;
        }
    }
    if (*text == 'e' || *text == 'E')
    {
        text++;
        const bool negativeExponent = *text == '-';
        if (negativeExponent || *text == '+')
        {
            text++;
        }
        int value = 0;
        for (; isDigit(*text); text++)
        {
            value = value < 10000 ? value * 10 + (*text - '0') : value;
        }
        exponent += negativeExponent ? -value : value;
    }
    if (mantissa != 0.0)
    {
        mantissa = exponent < 0 ? mantissa / std::pow(10.0, -exponent) : mantissa * std::pow(10.0, exponent);
    }
    return negative ? -mantissa : mantissa;
}

} // namespace

#define CGLTF_ATOF(text) ParseJsonNumber(text)
#define CGLTF_IMPLEMENTATION
#include "cgltf.h"
