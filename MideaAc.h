// Warstwa ramek klimatyzatora Midea (typ 0xAC): GetState / SetState / parsowanie stanu.
// Brak zależności od Arduino - można kompilować na PC (g++) i porównywać z msmart-ng.
// Port z: mill1000/midea-msmart (msmart/frame.py, crc8.py, device/AC/command.py).
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace midea {

enum Mode : uint8_t {
  MODE_AUTO = 1,
  MODE_COOL = 2,
  MODE_DRY = 3,
  MODE_HEAT = 4,
  MODE_FAN_ONLY = 5,
  MODE_SMART_DRY = 6,
};

// Prędkość wentylatora: 1..100, 102 = AUTO (jak w msmart-ng).
static const uint8_t FAN_AUTO = 102;

struct AcState {
  bool valid = false;  // true po poprawnym sparsowaniu odpowiedzi 0xC0
  bool power_on = false;
  float target_temperature = 25.0f;
  uint8_t mode = MODE_AUTO;
  uint8_t fan_speed = FAN_AUTO;
  uint8_t swing_mode = 0;
  bool turbo = false;
  bool eco = false;
  bool sleep = false;
  bool fahrenheit = false;
  bool follow_me = false;
  bool purifier = false;
  bool aux_heat = false;
  bool independent_aux_heat = false;
  bool freeze_protection = false;
  uint8_t target_humidity = 40;
  bool indoor_valid = false;
  float indoor_temperature = 0;
  bool outdoor_valid = false;
  float outdoor_temperature = 0;
  bool display_on = true;
  uint8_t error_code = 0;
};

uint8_t crc8(const uint8_t *data, size_t len);
uint8_t frameChecksum(const uint8_t *data, size_t len);

// Zwracają długość ramki lub 0 przy zbyt małym buforze.
size_t buildGetState(uint8_t *out, size_t cap, uint8_t msgId);
size_t buildSetState(uint8_t *out, size_t cap, uint8_t msgId, const AcState &s, bool beep);

// Waliduje ramkę (checksum, typ 0xAC, CRC) i jeśli to odpowiedź 0xC0 - wypełnia stan.
// Zwraca true tylko dla poprawnej odpowiedzi stanu.
bool parseStateFrame(const uint8_t *frame, size_t len, AcState &out);

}  // namespace midea
