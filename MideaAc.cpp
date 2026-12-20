#include "MideaAc.h"

#include <math.h>
#include <string.h>

namespace midea {

static const uint8_t kCrc8Table[256] = {
  0x00, 0x5E, 0xBC, 0xE2, 0x61, 0x3F, 0xDD, 0x83,
  0xC2, 0x9C, 0x7E, 0x20, 0xA3, 0xFD, 0x1F, 0x41,
  0x9D, 0xC3, 0x21, 0x7F, 0xFC, 0xA2, 0x40, 0x1E,
  0x5F, 0x01, 0xE3, 0xBD, 0x3E, 0x60, 0x82, 0xDC,
  0x23, 0x7D, 0x9F, 0xC1, 0x42, 0x1C, 0xFE, 0xA0,
  0xE1, 0xBF, 0x5D, 0x03, 0x80, 0xDE, 0x3C, 0x62,
  0xBE, 0xE0, 0x02, 0x5C, 0xDF, 0x81, 0x63, 0x3D,
  0x7C, 0x22, 0xC0, 0x9E, 0x1D, 0x43, 0xA1, 0xFF,
  0x46, 0x18, 0xFA, 0xA4, 0x27, 0x79, 0x9B, 0xC5,
  0x84, 0xDA, 0x38, 0x66, 0xE5, 0xBB, 0x59, 0x07,
  0xDB, 0x85, 0x67, 0x39, 0xBA, 0xE4, 0x06, 0x58,
  0x19, 0x47, 0xA5, 0xFB, 0x78, 0x26, 0xC4, 0x9A,
  0x65, 0x3B, 0xD9, 0x87, 0x04, 0x5A, 0xB8, 0xE6,
  0xA7, 0xF9, 0x1B, 0x45, 0xC6, 0x98, 0x7A, 0x24,
  0xF8, 0xA6, 0x44, 0x1A, 0x99, 0xC7, 0x25, 0x7B,
  0x3A, 0x64, 0x86, 0xD8, 0x5B, 0x05, 0xE7, 0xB9,
  0x8C, 0xD2, 0x30, 0x6E, 0xED, 0xB3, 0x51, 0x0F,
  0x4E, 0x10, 0xF2, 0xAC, 0x2F, 0x71, 0x93, 0xCD,
  0x11, 0x4F, 0xAD, 0xF3, 0x70, 0x2E, 0xCC, 0x92,
  0xD3, 0x8D, 0x6F, 0x31, 0xB2, 0xEC, 0x0E, 0x50,
  0xAF, 0xF1, 0x13, 0x4D, 0xCE, 0x90, 0x72, 0x2C,
  0x6D, 0x33, 0xD1, 0x8F, 0x0C, 0x52, 0xB0, 0xEE,
  0x32, 0x6C, 0x8E, 0xD0, 0x53, 0x0D, 0xEF, 0xB1,
  0xF0, 0xAE, 0x4C, 0x12, 0x91, 0xCF, 0x2D, 0x73,
  0xCA, 0x94, 0x76, 0x28, 0xAB, 0xF5, 0x17, 0x49,
  0x08, 0x56, 0xB4, 0xEA, 0x69, 0x37, 0xD5, 0x8B,
  0x57, 0x09, 0xEB, 0xB5, 0x36, 0x68, 0x8A, 0xD4,
  0x95, 0xCB, 0x29, 0x77, 0xF4, 0xAA, 0x48, 0x16,
  0xE9, 0xB7, 0x55, 0x0B, 0x88, 0xD6, 0x34, 0x6A,
  0x2B, 0x75, 0x97, 0xC9, 0x4A, 0x14, 0xF6, 0xA8,
  0x74, 0x2A, 0xC8, 0x96, 0x15, 0x4B, 0xA9, 0xF7,
  0xB6, 0xE8, 0x0A, 0x54, 0xD7, 0x89, 0x6B, 0x35
};

static const uint8_t DEVICE_TYPE_AC = 0xAC;
static const uint8_t FRAME_CONTROL = 0x02;
static const uint8_t FRAME_QUERY = 0x03;
static const size_t HEADER_LEN = 10;

uint8_t crc8(const uint8_t *data, size_t len) {
  uint8_t crc = 0;
  for (size_t i = 0; i < len; i++) crc = kCrc8Table[(crc ^ data[i]) & 0xFF];
  return crc;
}

uint8_t frameChecksum(const uint8_t *data, size_t len) {
  uint32_t sum = 0;
  for (size_t i = 0; i < len; i++) sum += data[i];
  return (uint8_t)((~sum + 1) & 0xFF);
}

// payload = dane komendy (bez message id i crc). Buduje pełną ramkę 0xAA...
static size_t buildFrame(uint8_t *out, size_t cap, uint8_t frameType, uint8_t msgId,
                         const uint8_t *data, size_t dataLen) {
  // dane + msgId + crc
  size_t bodyLen = dataLen + 2;
  size_t total = HEADER_LEN + bodyLen + 1;  // + checksum
  if (cap < total) return 0;

  memset(out, 0, HEADER_LEN);
  out[0] = 0xAA;
  out[1] = (uint8_t)(bodyLen + HEADER_LEN);
  out[2] = DEVICE_TYPE_AC;
  out[8] = 0;  // wersja protokołu urządzenia
  out[9] = frameType;

  memcpy(out + HEADER_LEN, data, dataLen);
  out[HEADER_LEN + dataLen] = msgId;
  out[HEADER_LEN + dataLen + 1] = crc8(out + HEADER_LEN, dataLen + 1);
  out[total - 1] = frameChecksum(out + 1, total - 2);
  return total;
}

size_t buildGetState(uint8_t *out, size_t cap, uint8_t msgId) {
  const uint8_t data[] = {
      0x41,                                // get state
      0x81, 0x00, 0xFF, 0x03, 0xFF, 0x00,  // unknown
      0x02,                                // temperature type: INDOOR
      0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
      0x03,                                // unknown
  };
  return buildFrame(out, cap, FRAME_QUERY, msgId, data, sizeof(data));
}

size_t buildSetState(uint8_t *out, size_t cap, uint8_t msgId, const AcState &s, bool beepOn) {
  const uint8_t CONTROL_SOURCE = 0x2;
  uint8_t beep = beepOn ? 0x40 : 0;
  uint8_t power = s.power_on ? 0x1 : 0;

  double integralD;
  double frac = modf((double)s.target_temperature, &integralD);
  int integral = (int)integralD;

  uint8_t temperature, temperatureAlt;
  if (integral >= 17 && integral <= 30) {
    temperature = (uint8_t)((integral - 16) & 0xF);
    temperatureAlt = 0;
  } else {
    temperature = 0;
    temperatureAlt = (uint8_t)((integral - 12) & 0x1F);
  }
  if (frac > 0) temperature |= 0x10;

  uint8_t mode = (uint8_t)((s.mode & 0x7) << 5);
  uint8_t swing = (uint8_t)(0x30 | (s.swing_mode & 0x3F));

  uint8_t eco = s.eco ? 0x80 : 0;
  uint8_t purifier = s.purifier ? 0x20 : 0;
  uint8_t auxHeat = s.aux_heat ? 0x08 : 0;
  uint8_t forceAuxHeat = 0;  // jak w msmart-ng (force_aux_heat nieużywane)

  uint8_t sleep = s.sleep ? 0x01 : 0;
  uint8_t turbo = s.turbo ? 0x02 : 0;
  uint8_t fahrenheit = s.fahrenheit ? 0x04 : 0;

  uint8_t turboAlt = s.turbo ? 0x20 : 0;
  uint8_t followMe = s.follow_me ? 0x80 : 0;
  uint8_t humidity = s.target_humidity & 0x7F;
  uint8_t freeze = s.freeze_protection ? 0x80 : 0;
  uint8_t indepAux = s.independent_aux_heat ? 0x08 : 0;

  const uint8_t data[] = {
      0x40,
      (uint8_t)(CONTROL_SOURCE | beep | power),
      (uint8_t)(temperature | mode),
      s.fan_speed,
      0x7F, 0x7F, 0x00,
      swing,
      (uint8_t)(followMe | turboAlt),
      (uint8_t)(eco | purifier | forceAuxHeat | auxHeat),
      (uint8_t)(sleep | turbo | fahrenheit),
      0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
      temperatureAlt,
      humidity,
      0x00,
      freeze,
      indepAux,
      0x00,
  };
  return buildFrame(out, cap, FRAME_CONTROL, msgId, data, sizeof(data));
}

static bool parseTemperature(uint8_t data, float decimals, bool fahrenheit, float &out) {
  if (data == 0xFF) return false;
  float temperature = ((int)data - 50) / 2.0f;
  if (!fahrenheit && decimals != 0) {
    out = (float)(int)temperature + (temperature >= 0 ? decimals : -decimals);
    return true;
  }
  if (decimals >= 0.5f) {
    out = (float)(int)temperature + (temperature >= 0 ? 0.5f : -0.5f);
    return true;
  }
  out = temperature;
  return true;
}

bool parseStateFrame(const uint8_t *frame, size_t len, AcState &out) {
  if (len < HEADER_LEN + 3) return false;
  if (frame[0] != 0xAA || frame[1] != len - 1) return false;
  if (frame[len - 1] != frameChecksum(frame + 1, len - 2)) return false;
  if (frame[2] != DEVICE_TYPE_AC) return false;
  if (frame[10] != 0xC0) return false;  // ResponseId::STATE

  // Payload = frame[10 .. len-3], CRC = frame[len-2]
  const uint8_t *p = frame + 10;
  size_t plen = len - 10 - 2;  // bez crc i checksum
  uint8_t crc = frame[len - 2];
  if (crc != crc8(p, plen) && crc != frameChecksum(p, plen)) return false;
  if (plen < 17) return false;

  AcState s = out;  // zachowaj pola, których odpowiedź nie niesie
  s.power_on = (p[1] & 0x1) != 0;

  s.target_temperature = (float)(p[2] & 0xF) + 16.0f;
  if (p[2] & 0x10) s.target_temperature += 0.5f;
  s.mode = (p[2] >> 5) & 0x7;

  s.fan_speed = p[3] & 0x7F;
  s.swing_mode = p[7] & 0xF;

  s.turbo = (p[8] & 0x20) != 0;
  s.independent_aux_heat = (p[8] & 0x40) != 0;
  s.follow_me = (p[8] & 0x80) != 0;

  s.eco = (p[9] & 0x10) != 0;
  s.purifier = (p[9] & 0x20) != 0;
  s.aux_heat = (p[9] & 0x08) != 0;

  s.sleep = (p[10] & 0x1) != 0;
  s.turbo = s.turbo || ((p[10] & 0x2) != 0);
  s.fahrenheit = (p[10] & 0x4) != 0;

  s.indoor_valid = parseTemperature(p[11], (p[15] & 0xF) / 10.0f, s.fahrenheit, s.indoor_temperature);
  s.outdoor_valid = parseTemperature(p[12], (p[15] >> 4) / 10.0f, s.fahrenheit, s.outdoor_temperature);

  uint8_t alt = p[13] & 0x1F;
  if (alt != 0) {
    s.target_temperature = (float)(alt + 12);
    if (p[2] & 0x10) s.target_temperature += 0.5f;
  }

  s.display_on = (p[14] != 0x70);
  s.error_code = p[16];

  if (plen >= 20) s.target_humidity = p[19] & 0x7F;
  if (plen >= 22) s.freeze_protection = (p[21] & 0x80) != 0;

  s.valid = true;
  out = s;
  return true;
}

}  // namespace midea
