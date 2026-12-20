#pragma once
#include <stdint.h>

namespace midea {

// Odejmowanie uint32_t działa również po przepełnieniu millis().
inline uint32_t remainingMs(uint32_t start, uint32_t now, uint32_t timeout) {
  const uint32_t elapsed = now - start;
  return elapsed < timeout ? timeout - elapsed : 0;
}

}  // namespace midea
