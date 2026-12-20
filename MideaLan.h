// Klient lokalny Midea LAN (protokół V3, port 6444) dla ESP32 (Arduino core 3.x / mbedTLS 3.x).
// Port z: mill1000/midea-msmart (msmart/lan.py).
#pragma once
#include <Arduino.h>
#include <WiFi.h>

#include "MideaAc.h"

class MideaLan {
 public:
  // token: zwykle 64 bajty, key: 32 bajty (AES-256) - z msmart-ng.
  bool begin(IPAddress ip, uint16_t port, uint64_t deviceId, const uint8_t *token, size_t tokenLen,
             const uint8_t *key, size_t keyLen);

  bool connectAndAuth();  // TCP + handshake V3
  void disconnect();
  bool connected();
  bool authenticated() const { return _authed; }

  // Wysyła ramkę AC (0xAA...) opakowaną w V2 -> V3 i czeka na ramki odpowiedzi.
  bool sendFrame(const uint8_t *frame, size_t len);
  // Odbiera jedną ramkę AC (0xAA...). Zwraca false przy timeout/błędzie.
  bool receiveFrame(uint8_t *out, size_t cap, size_t &outLen, uint32_t timeoutMs);

  const uint8_t *localKey() const { return _localKey; }  // 32 B, do porównania z logiem msmart-ng
  uint32_t authAgeMs() const { return _authed ? millis() - _authAt : 0; }

 private:
  static const size_t MAX_PACKET = 512;

  bool readExact(uint8_t *buf, size_t n, uint32_t timeoutMs);
  bool receiveV3Packet(uint8_t *out, size_t cap, size_t &len, uint32_t timeoutMs);
  bool writeAll(const uint8_t *buf, size_t n);

  size_t encodeV2(const uint8_t *frame, size_t len, uint8_t *out, size_t cap);
  bool decodeV2(const uint8_t *pkt, size_t len, uint8_t *frame, size_t cap, size_t &frameLen);

  bool sendHandshake();
  bool receiveHandshake();
  size_t encodeV3Request(const uint8_t *data, size_t len, uint8_t *out, size_t cap);
  bool decodeV3Encrypted(const uint8_t *pkt, size_t len, uint8_t *data, size_t cap, size_t &dataLen);

  WiFiClient _client;
  IPAddress _ip;
  uint16_t _port = 6444;
  uint64_t _deviceId = 0;
  uint8_t _token[128];
  size_t _tokenLen = 0;
  uint8_t _key[32];
  uint8_t _localKey[32];
  bool _authed = false;
  uint32_t _authAt = 0;
  uint16_t _packetId = 0;
  uint8_t _encKey[16];  // md5(SIGN_KEY)
};
