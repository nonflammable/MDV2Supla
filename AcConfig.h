#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace acconfig {

inline int hexDigit(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

template <size_t N>
bool decodeHex(const char *hex, uint8_t (&out)[N]) {
  if (!hex || strlen(hex) != 2 * N) return false;
  for (size_t i = 0; i < N; ++i) {
    int hi = hexDigit(hex[2 * i]);
    int lo = hexDigit(hex[2 * i + 1]);
    if (hi < 0 || lo < 0) return false;
    out[i] = (hi << 4) | lo;
  }
  return true;
}

}  // namespace acconfig
