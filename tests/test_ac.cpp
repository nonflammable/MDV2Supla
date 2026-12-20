#include <cassert>
#include <initializer_list>
#include "AcConfig.h"
#include "AcMapping.h"
#include "AcTimeout.h"

static void testConfig() {
  uint8_t bytes[2];
  assert(acconfig::decodeHex("aB09", bytes));
  assert(bytes[0] == 0xAB && bytes[1] == 9);
  for (const char *invalid : {"", "abc", "abcde", "0g00", "-100", " 123"}) {
    assert(!acconfig::decodeHex(invalid, bytes));
  }
}

static void testTimeout() {
  const uint32_t start = UINT32_MAX - 9;
  assert(midea::remainingMs(start, start, 20) == 20);
  assert(midea::remainingMs(start, 0, 20) == 10);
  assert(midea::remainingMs(start, 10, 20) == 0);
  assert(midea::remainingMs(start, 11, 20) == 0);
}

static void testMapping() {
  assert(acmap::wholeDegree(2310, 2300) == 2400);
  assert(acmap::wholeDegree(2290, 2300) == 2200);
  assert(acmap::wholeDegree(2350, 2350) == 2350);
  assert(acmap::wholeDegree(INT16_MIN, 2300) == INT16_MIN);
  float t = 0;
  assert(!acmap::suplaTargetForAc(SUPLA_HVAC_MODE_COOL, 2200, INT16_MIN, t));
  assert(acmap::suplaTargetForAc(SUPLA_HVAC_MODE_HEAT_COOL, 2100, 2300, t) && t == 22);
  assert(acmap::suplaTargetForAc(SUPLA_HVAC_MODE_HEAT, 1600, INT16_MIN, t) && t == 17);
  assert(acmap::suplaTargetForAc(SUPLA_HVAC_MODE_COOL, INT16_MIN, 3150, t) && t == 30);
}

static void testFrames() {
  uint8_t frame[64];
  midea::AcState state;
  const size_t n = midea::buildSetState(frame, sizeof(frame), 42, state, true);
  assert(n == 37 && frame[1] == n - 1 && frame[n - 3] == 42);
  assert(midea::frameChecksum(frame + 1, n - 1) == 0);
  assert(!midea::buildSetState(frame, n - 1, 42, state, true));

  uint8_t response[30] = {0xAA, 29, 0xAC};
  uint8_t *p = response + 10;
  p[0] = 0xC0;
  p[1] = 1;
  p[2] = (midea::MODE_COOL << 5) | 0x17;
  p[11] = 95;
  p[12] = 0xFF;
  response[28] = midea::crc8(p, 18);
  response[29] = midea::frameChecksum(response + 1, 28);
  assert(midea::parseStateFrame(response, sizeof(response), state));
  assert(state.valid && state.power_on && state.mode == midea::MODE_COOL);
  assert(state.target_temperature == 23.5f);
  assert(state.indoor_valid && state.indoor_temperature == 22.5f && !state.outdoor_valid);

  for (size_t len = 0; len < sizeof(response); ++len) {
    assert(!midea::parseStateFrame(response, len, state));
  }
  state.power_on = false;
  response[1]--;
  response[29] = midea::frameChecksum(response + 1, 28);
  assert(!midea::parseStateFrame(response, sizeof(response), state));
  response[1]++;
  response[28] ^= 1;
  response[29] = midea::frameChecksum(response + 1, 28);
  assert(!midea::parseStateFrame(response, sizeof(response), state));
  assert(!state.power_on);
}

int main() {
  testConfig();
  testTimeout();
  testMapping();
  testFrames();
}
