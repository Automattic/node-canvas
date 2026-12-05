#pragma once

#include <cctype>
#include <cstdint>

#define LOG_LEVEL 0

#if LOG_LEVEL > 0
#include <iostream>
#define LOG(fmt, ...) printf(fmt, ##__VA_ARGS__)
#else
#define LOG(fmt, ...)
#endif

inline bool streq_casein(std::string& str1, std::string& str2) {
  return str1.size() == str2.size() && std::equal(str1.begin(), str1.end(), str2.begin(), [](char& c1, char& c2) {
    return c1 == c2 || std::toupper(c1) == std::toupper(c2);
  });
}

// Gets a code point from a UTF-8 string (no error handling)
inline uint32_t
codePointAtUtf8(const char8_t* str, size_t len, size_t* idx) {
  uint32_t code = str[(*idx)++];
  if (code < 0x80) return code;

  int extra = code >= 0xf0 ? 3 : code >= 0xe0 ? 2 : 1;
  code &= 0x3f >> extra;

  while (extra-- && *idx < len) {
    code = (code << 6) | (str[(*idx)++] & 0x3f);
  }

  return code;
}

// Gets a code point from a UTF-16 string (no error handling)
inline uint32_t
codePointAtUtf16(char16_t* str, size_t len, size_t* idx) {
  uint16_t hi, low;
  uint16_t code = str[(*idx)++];

  // High surrogate
  if (0xd800 <= code && code <= 0xdbff) {
    hi = code;
    if (*idx < len) {
      low = str[(*idx)++];
      if (0xdc00 <= low && low <= 0xdfff) {
        return ((hi - 0xd800) * 0x400) + (low - 0xdc00) + 0x10000;
      }
    }
    return hi;
  }

  return code;
}
