#include "MideaAcClient.h"
#include "AcTimeout.h"

static const uint32_t REAUTH_AFTER_MS = 11UL * 60UL * 60UL * 1000UL;  // klucz lokalny wygasa po 12 h

bool MideaAcClient::ensureConnected() {
  if (_lan.connected() && _lan.authenticated() && _lan.authAgeMs() < REAUTH_AFTER_MS) return true;
  return _lan.connectAndAuth();
}

bool MideaAcClient::exchange(const uint8_t *frame, size_t len) {
  for (int attempt = 0; attempt < 3; attempt++) {
    if (!ensureConnected()) {
      delay(500);
      continue;
    }
    // Wyrzuć ewentualne niezamawiane ramki, zanim wyślemy zapytanie
    uint8_t buf[256];
    size_t n;
    const uint32_t drainStart = millis();
    while (millis() - drainStart < 100 && _lan.receiveFrame(buf, sizeof(buf), n, 20)) {
    }
    if (!_lan.authenticated()) continue;

    if (!_lan.sendFrame(frame, len)) {
      _lan.disconnect();
      continue;
    }

    bool got = false;
    const uint32_t start = millis();
    while (_lan.authenticated()) {
      uint32_t wait = midea::remainingMs(start, millis(), 4000);
      if (!wait) break;
      if (got && wait > 250) wait = 250;
      if (!_lan.receiveFrame(buf, sizeof(buf), n, wait)) {
        if (got) break;
        continue;
      }
      if (midea::parseStateFrame(buf, n, state)) got = true;
    }
    if (got) return true;
    _lan.disconnect();  // brak odpowiedzi -> nowe połączenie przy kolejnej próbie
  }
  return false;
}

bool MideaAcClient::refresh() {
  uint8_t frame[64];
  size_t n = midea::buildGetState(frame, sizeof(frame), ++_msgId);
  return n && exchange(frame, n);
}

bool MideaAcClient::applyDesired(const midea::AcState &d) {
  uint8_t frame[96];
  size_t n = midea::buildSetState(frame, sizeof(frame), ++_msgId, d, _beep);
  return n && exchange(frame, n);  // odpowiedź na SetState to ramka 0xC0 -> aktualizuje state
}

bool MideaAcClient::setPower(bool on) {
  if (!state.valid && !refresh()) return false;
  midea::AcState d = state;
  d.power_on = on;
  return applyDesired(d);
}

bool MideaAcClient::setTargetTemperature(float c) {
  if (!state.valid && !refresh()) return false;
  midea::AcState d = state;
  d.target_temperature = c;
  return applyDesired(d);
}

bool MideaAcClient::setMode(uint8_t mode) {
  if (!state.valid && !refresh()) return false;
  midea::AcState d = state;
  d.mode = mode;
  return applyDesired(d);
}

bool MideaAcClient::setFanSpeed(uint8_t speed) {
  if (!state.valid && !refresh()) return false;
  midea::AcState d = state;
  d.fan_speed = speed;
  return applyDesired(d);
}

bool MideaAcClient::setSwing(uint8_t swing) {
  if (!state.valid && !refresh()) return false;
  midea::AcState d = state;
  d.swing_mode = swing;
  return applyDesired(d);
}
