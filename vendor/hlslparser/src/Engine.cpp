
#include "Engine.h"
#include "CharClass.h"
#include <cctype>

//#include "libprojectM/Logging.hpp"

#include <cmath>   // isfinite
#include <cstdio>  // vsnprintf
#include <cstring> // strcmp, strcasecmp
#include <cstdlib> // strtol
#include <locale>
#include <string>
#include <sstream>
#include <vector>


namespace M4 {

// Engine/String.cpp

int String_PrintfArgList(char * buffer, int size, const char * format, va_list args) {

    va_list tmp;
    va_copy(tmp, args);

#if _MSC_VER >= 1400
	int n = vsnprintf_s(buffer, size, _TRUNCATE, format, tmp);
#else
	int n = vsnprintf(buffer, size, format, tmp);
#endif

    va_end(tmp);

	if (n < 0 || n > size) return -1;
	return n;
}

int String_Printf(char * buffer, int size, const char * format, ...) {

    va_list args;
    va_start(args, format);

    int n = String_PrintfArgList(buffer, size, format, args);

    va_end(args);

	return n;
}

// float's max_digits10: this many significant digits always read back as the same float.
static const int kFloatLiteralMaxDigits = 9;

// The digits the printers have always used. A float that is exact at six digits ("0.1", "2.5")
// keeps its text, so only a literal that six digits rounded changes. Set to
// kFloatLiteralMaxDigits to print every float with nine digits ("0.100000001").
static const int kFloatLiteralMinDigits = 6;

// Reads text the way the tokenizer reads a literal of the preset (a double, then a float). Not
// "iss >> float": libc++ reports a denormal as a failed read, which would print those with nine digits
// and the same float differently on the browser's library than on the native one.
static bool ReadsBackAs(const std::string & text, float value) {
    std::istringstream iss(text);
    iss.imbue(std::locale::classic());
    double parsed = 0.0;
    iss >> parsed;
    return !iss.fail() && static_cast<float>(parsed) == value;
}

int String_FormatFloatLiteral(char * buffer, int size, float value) {
    if (!std::isfinite(value)) return -1;

    std::string text;
    for (int digits = kFloatLiteralMinDigits; digits <= kFloatLiteralMaxDigits; ++digits) {
        // Not the process or global locale: it can write "0,5".
        std::ostringstream oss;
        oss.imbue(std::locale::classic());
        oss.precision(digits);
        oss << value;
        text = oss.str();

        if (ReadsBackAs(text, value)) break;
    }

    // The loop ends on nine digits whatever the last read said: nine are always enough.
    const int n = String_Printf(buffer, size, "%s", text.c_str());
    return n >= size ? -1 : n;
}

int String_FormatFloat(char * buffer, int size, float value) {
    char literal[64];
    if (String_FormatFloatLiteral(literal, sizeof(literal), value) < 0) return -1;

    return String_Printf(buffer, size, "float(%s)", literal);
}

bool String_Equal(const char * a, const char * b) {
	if (a == b) return true;
	if (a == NULL || b == NULL) return false;
	return strcmp(a, b) == 0;
}

bool String_EqualNoCase(const char * a, const char * b) {
	if (a == b) return true;
	if (a == NULL || b == NULL) return false;
#if _MSC_VER
	return _stricmp(a, b) == 0;
#else
	return strcasecmp(a, b) == 0;
#endif
}

static inline double iss_strtod(const char * in, char ** end) {
    char * in_var = const_cast<char *>(in);

    // The tokenizer calls this for every token, so only the characters that can form a number
    // are passed to the stream.
    const char * numEnd = in;
    while (IsDigitChar(*numEnd) || *numEnd == '.' || *numEnd == 'e' || *numEnd == 'E' ||
           ((*numEnd == '+' || *numEnd == '-') && numEnd > in && (numEnd[-1] == 'e' || numEnd[-1] == 'E')))
        ++numEnd;
    if (numEnd == in) {
        *end = in_var;
        return 0.0;
    }

    double df;
    std::istringstream iss(std::string(in, numEnd));
    iss.imbue(std::locale::classic());
    iss >> df;
    if(iss.fail()) {
        *end = in_var;
        return 0.0;
    }
    if(iss.eof()) {
        *end = in_var + (numEnd - in);
        return df;
    }

    std::streampos pos = iss.tellg();
    if(iss.fail()) {
        *end = in_var;
        return 0.0;
    }
    *end = in_var + pos;
    return df;
}

double String_ToDouble(const char * str, char ** endptr) {
	return iss_strtod(str, endptr);
}

int String_ToInteger(const char * str, char ** endptr) {
	return strtol(str, endptr, 10);
}

//int String_ToIntegerHex(const char * str, char ** endptr) {
//	return strtol(str, endptr, 16);
//}



// Engine/Log.cpp

void Log_Error(const char * format, ...) {
    va_list args;
    va_start(args, format);
    Log_ErrorArgList(format, args);
    va_end(args);
}

void Log_ErrorArgList(const char * format, va_list args) {
    //using libprojectM::Logging;

    va_list tmp;
    va_copy(tmp, args);
    std::vector<char> buffer(static_cast<size_t>(std::vsnprintf(nullptr, 0, format, tmp)) + 1, '\0');
    va_end(tmp);
    vsnprintf(buffer.data(), buffer.size(), format, args );
    //LOG_ERROR("[HLSLParser] " + std::string(buffer.data()));
}


// Engine/StringPool.cpp

StringPool::StringPool(Allocator * allocator) : stringArray(allocator) {
}
StringPool::~StringPool() {
    for (int i = 0; i < stringArray.GetSize(); i++) {
        free((void *)stringArray[i]);
        stringArray[i] = NULL;
    }
}

const char * StringPool::AddString(const char * string) {
    for (int i = 0; i < stringArray.GetSize(); i++) {
        if (String_Equal(stringArray[i], string)) return stringArray[i];
    }
#if _MSC_VER
    const char * dup = _strdup(string);
#else
    const char * dup = strdup(string);
#endif
    stringArray.PushBack(dup);
    return dup;
}

// @@ From mprintf.cpp
static char *mprintf_valist(int size, const char *fmt, va_list args) {
    ASSERT(size > 0);
    char *res = NULL;
    va_list tmp;

    while (1) {
        res = new char[size];
        if (!res) return NULL;

        va_copy(tmp, args);
        int len = vsnprintf(res, size, fmt, tmp);
        va_end(tmp);

        if ((len >= 0) && (size >= len + 1)) {
            break;
        }

        delete [] res;

        if (len > -1 ) {
            size = len + 1;
        }
        else {
            size *= 2;
        }
    }

    return res;
}

const char * StringPool::AddStringFormatList(const char * format, va_list args) {
    va_list tmp;
    va_copy(tmp, args);
    const char * string = mprintf_valist(256, format, tmp);
    va_end(tmp);

    for (int i = 0; i < stringArray.GetSize(); i++) {
        if (String_Equal(stringArray[i], string)) {
            delete [] string;
            return stringArray[i];
        }
    }

    stringArray.PushBack(string);
    return string;
}

const char * StringPool::AddStringFormat(const char * format, ...) {
    va_list args;
    va_start(args, format);
    const char * string = AddStringFormatList(format, args);
    va_end(args);

    return string;
}

bool StringPool::GetContainsString(const char * string) const {
    for (int i = 0; i < stringArray.GetSize(); i++) {
        if (String_Equal(stringArray[i], string)) return true;
    }
    return false;
}

} // M4 namespace
