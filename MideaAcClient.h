// Wysokopoziomowy klient: refresh() / ustawianie trybu, temperatury, wentylatora, zasilania.
#pragma once
#include "MideaAc.h"
#include "MideaLan.h"

class MideaAcClient {
 public:
  explicit MideaAcClient(MideaLan &lan) : _lan(lan) {}

  midea::AcState state;  // ostatni znany stan z urządzenia

  bool refresh();  // GetState
  bool setPower(bool on);
  bool setTargetTemperature(float celsius);
  bool setMode(uint8_t mode);       // midea::Mode
  bool setFanSpeed(uint8_t speed);  // 1..100 lub midea::FAN_AUTO
  bool setSwing(uint8_t swing);     // 0=off, 0xC=pion, 0x3=poziom, 0xF=oba
  void setBeep(bool b) { _beep = b; }
  // Wysyła pełny stan docelowy jedną komendą SetState (odpowiedź aktualizuje `state`).
  bool apply(const midea::AcState &desired) { return applyDesired(desired); }

 private:
  bool ensureConnected();
  bool exchange(const uint8_t *frame, size_t len);
  bool applyDesired(const midea::AcState &desired);

  MideaLan &_lan;
  uint8_t _msgId = 0;
  bool _beep = false;
};
