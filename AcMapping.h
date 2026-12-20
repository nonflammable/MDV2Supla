// Mapowanie trybów i temperatur SUPLA HVAC <-> Midea AC. Bez zależności od Arduino/SUPLA.
#pragma once
#include <math.h>
#include <stdint.h>
#include <stdlib.h>

#include "MideaAc.h"

// Wartości z proto.h (SuplaDevice 26.12) - zabezpieczenie na wypadek kompilacji poza SUPLA.
#ifndef SUPLA_HVAC_MODE_OFF
#define SUPLA_HVAC_MODE_NOT_SET 0
#define SUPLA_HVAC_MODE_OFF 1
#define SUPLA_HVAC_MODE_HEAT 2
#define SUPLA_HVAC_MODE_COOL 3
#define SUPLA_HVAC_MODE_HEAT_COOL 4
#define SUPLA_HVAC_MODE_FAN_ONLY 6
#define SUPLA_HVAC_MODE_DRY 7
#endif

namespace acmap {

static const float AC_MIN_C = 17.0f;
static const float AC_MAX_C = 30.0f;
static const float AC_STEP_C = 1.0f;  // klimatyzator zmienia temperaturę co 1 °C

// Stan klimatyzatora -> tryb SUPLA
inline int acToSuplaMode(const midea::AcState &s) {
  if (!s.power_on) return SUPLA_HVAC_MODE_OFF;
  switch (s.mode) {
    case midea::MODE_COOL: return SUPLA_HVAC_MODE_COOL;
    case midea::MODE_HEAT: return SUPLA_HVAC_MODE_HEAT;
    case midea::MODE_DRY:
    case midea::MODE_SMART_DRY: return SUPLA_HVAC_MODE_DRY;
    case midea::MODE_FAN_ONLY: return SUPLA_HVAC_MODE_FAN_ONLY;
    case midea::MODE_AUTO:
    default: return SUPLA_HVAC_MODE_HEAT_COOL;
  }
}

// Tryb SUPLA -> tryb Midea. Zwraca false dla OFF/NOT_SET/komend (wtedy nie ma trybu do ustawienia).
inline bool suplaToAcMode(int m, uint8_t &acMode) {
  switch (m) {
    case SUPLA_HVAC_MODE_COOL: acMode = midea::MODE_COOL; return true;
    case SUPLA_HVAC_MODE_HEAT: acMode = midea::MODE_HEAT; return true;
    case SUPLA_HVAC_MODE_DRY: acMode = midea::MODE_DRY; return true;
    case SUPLA_HVAC_MODE_FAN_ONLY: acMode = midea::MODE_FAN_ONLY; return true;
    case SUPLA_HVAC_MODE_HEAT_COOL: acMode = midea::MODE_AUTO; return true;
    default: return false;
  }
}

// Zakres i krok klimatyzatora: 17..30 °C co AC_STEP_C
inline float clampRound(float c) {
  if (c < AC_MIN_C) c = AC_MIN_C;
  if (c > AC_MAX_C) c = AC_MAX_C;
  return floorf(c / AC_STEP_C + 0.5f) * AC_STEP_C;
}

inline bool isSet(int v) { return v > -27000; }  // INT16_MIN itp. = brak wartości

// Aplikacja SUPLA zmienia nastawę co 0,1 °C. Zaokrąglamy do pełnych stopni w kierunku zmiany:
// większa niż poprzednia -> w górę, mniejsza -> w dół (inaczej nie dałoby się ruszyć z miejsca).
// Wartości w setnych °C.
inline int wholeDegree(int newV, int prevV) {
  if (newV == prevV || !isSet(newV) || newV % 100 == 0) return newV;
  int base = (newV / 100) * 100;
  return (!isSet(prevV) || newV > prevV) ? base + 100 : base;
}
// Temperatura zadana dla AC z nastaw SUPLA (setne °C). false = tryb bez temperatury (fan/dry/off).
inline bool suplaTargetForAc(int mode, int heat, int cool, float &celsius) {
  switch (mode) {
    case SUPLA_HVAC_MODE_HEAT:
      if (!isSet(heat)) return false;
      celsius = clampRound(heat / 100.0f);
      return true;
    case SUPLA_HVAC_MODE_COOL:
      if (!isSet(cool)) return false;
      celsius = clampRound(cool / 100.0f);
      return true;
    case SUPLA_HVAC_MODE_HEAT_COOL:
      if (!isSet(heat) || !isSet(cool)) return false;
      celsius = clampRound((heat + cool) / 200.0f);
      return true;
    default: return false;
  }
}

}  // namespace acmap
