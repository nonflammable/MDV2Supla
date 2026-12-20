#include "MideaLan.h"
#include "AcTimeout.h"

#include <esp_random.h>
#include <mbedtls/aes.h>
#include <mbedtls/md5.h>
#include <mbedtls/sha256.h>
#include <mbedtls/version.h>
#include <time.h>

#ifndef MIDEA_DEBUG
#define MIDEA_DEBUG 0
#endif

static void dbgHex(const char *tag, const uint8_t *d, size_t n) {
#if MIDEA_DEBUG
  Serial.printf("[midea] %s (%u): ", tag, (unsigned)n);
  for (size_t i = 0; i < n; i++) Serial.printf("%02x", d[i]);
  Serial.println();
#else
  (void)tag; (void)d; (void)n;
#endif
}

#define DBG(...) do { if (MIDEA_DEBUG) Serial.printf(__VA_ARGS__); } while (0)

static const char SIGN_KEY[] = "xhdiwjnchekd4d512chdjx5d8e4c394D2D7S";

// ---------- krypto (mbedTLS 3.x; 2.x przez _ret) ----------
static void md5(const uint8_t *in, size_t n, uint8_t out[16]) {
#if MBEDTLS_VERSION_NUMBER >= 0x03000000
  mbedtls_md5(in, n, out);
#else
  mbedtls_md5_ret(in, n, out);
#endif
}

static void sha256(const uint8_t *in, size_t n, uint8_t out[32]) {
#if MBEDTLS_VERSION_NUMBER >= 0x03000000
  mbedtls_sha256(in, n, out, 0);
#else
  mbedtls_sha256_ret(in, n, out, 0);
#endif
}

// AES-CBC, IV = 16 zer, bez paddingu (len musi być wielokrotnością 16).
static bool aesCbc(const uint8_t *key, size_t keyBytes, bool encrypt, const uint8_t *in, uint8_t *out, size_t len) {
  if (len % 16) return false;
  mbedtls_aes_context ctx;
  mbedtls_aes_init(&ctx);
  uint8_t iv[16] = {0};
  int rc = encrypt ? mbedtls_aes_setkey_enc(&ctx, key, keyBytes * 8) : mbedtls_aes_setkey_dec(&ctx, key, keyBytes * 8);
  if (rc == 0) rc = mbedtls_aes_crypt_cbc(&ctx, encrypt ? MBEDTLS_AES_ENCRYPT : MBEDTLS_AES_DECRYPT, len, iv, in, out);
  mbedtls_aes_free(&ctx);
  return rc == 0;
}

// AES-ECB 128, jednoblokowo w pętli.
static bool aesEcb(const uint8_t key[16], bool encrypt, const uint8_t *in, uint8_t *out, size_t len) {
  if (len % 16) return false;
  mbedtls_aes_context ctx;
  mbedtls_aes_init(&ctx);
  int rc = encrypt ? mbedtls_aes_setkey_enc(&ctx, key, 128) : mbedtls_aes_setkey_dec(&ctx, key, 128);
  for (size_t i = 0; rc == 0 && i < len; i += 16)
    rc = mbedtls_aes_crypt_ecb(&ctx, encrypt ? MBEDTLS_AES_ENCRYPT : MBEDTLS_AES_DECRYPT, in + i, out + i);
  mbedtls_aes_free(&ctx);
  return rc == 0;
}

static bool constEq(const uint8_t *a, const uint8_t *b, size_t n) {
  uint8_t d = 0;
  for (size_t i = 0; i < n; i++) d |= a[i] ^ b[i];
  return d == 0;
}

// ---------- publiczne ----------
bool MideaLan::begin(IPAddress ip, uint16_t port, uint64_t deviceId, const uint8_t *token, size_t tokenLen,
                     const uint8_t *key, size_t keyLen) {
  if (tokenLen == 0 || tokenLen > sizeof(_token) || keyLen != 32) return false;
  _ip = ip;
  _port = port;
  _deviceId = deviceId;
  memcpy(_token, token, tokenLen);
  _tokenLen = tokenLen;
  memcpy(_key, key, keyLen);
  md5((const uint8_t *)SIGN_KEY, strlen(SIGN_KEY), _encKey);
  return true;
}

bool MideaLan::connected() { return _client.connected(); }

void MideaLan::disconnect() {
  _client.stop();
  _authed = false;
}

bool MideaLan::writeAll(const uint8_t *buf, size_t n) {
  size_t w = _client.write(buf, n);
  return w == n;
}

bool MideaLan::readExact(uint8_t *buf, size_t n, uint32_t timeoutMs) {
  uint32_t start = millis();
  size_t got = 0;
  while (got < n) {
    if (millis() - start >= timeoutMs) return false;
    if (!_client.connected() && !_client.available()) {
      disconnect();
      return false;
    }
    int avail = _client.available();
    if (avail > 0) {
      int r = _client.read(buf + got, n - got);
      if (r > 0) got += r;
    } else {
      delay(2);
    }
  }
  return true;
}

bool MideaLan::receiveV3Packet(uint8_t *out, size_t cap, size_t &len, uint32_t timeoutMs) {
  uint32_t start = millis();
  // Szukaj 0x83 0x70
  uint8_t b;
  bool have83 = false;
  while (true) {
    uint32_t left = midea::remainingMs(start, millis(), timeoutMs);
    if (!readExact(&b, 1, left)) return false;
    if (have83 && b == 0x70) break;
    have83 = (b == 0x83);
  }
  out[0] = 0x83;
  out[1] = 0x70;
  if (!readExact(out + 2, 4, 1000)) return false;  // size(2), 0x20, type
  size_t total = ((size_t)out[2] << 8 | out[3]) + 8;
  if (total > cap || total < 8) {
    DBG("[midea] bad v3 size %u\n", (unsigned)total);
    return false;
  }
  if (!readExact(out + 6, total - 6, 1000)) return false;
  len = total;
  dbgHex("rx", out, len);
  return true;
}

// ---------- V2 (5A5A) ----------
size_t MideaLan::encodeV2(const uint8_t *frame, size_t len, uint8_t *out, size_t cap) {
  if (len >= 256) return 0;
  size_t pad = 16 - (len % 16);  // PKCS7: zawsze dopełnienie 1..16
  size_t encLen = len + pad;
  size_t total = 40 + encLen + 16;
  if (cap < total) return 0;

  uint8_t plain[256];
  memcpy(plain, frame, len);
  memset(plain + len, (uint8_t)pad, pad);

  memset(out, 0, 40);
  out[0] = 0x5A; out[1] = 0x5A;
  out[2] = 0x01; out[3] = 0x11;
  out[4] = total & 0xFF; out[5] = (total >> 8) & 0xFF;  // długość little-endian
  out[6] = 0x20; out[7] = 0x00;
  // 8..11 message id = 0
  // timestamp (12..19): cs, s, min, h, d, m, yy, cc
  time_t now = time(nullptr);
  if (now > 1700000000) {
    struct tm t;
    gmtime_r(&now, &t);
    int year = t.tm_year + 1900;
    out[12] = 0; out[13] = t.tm_sec; out[14] = t.tm_min; out[15] = t.tm_hour;
    out[16] = t.tm_mday; out[17] = t.tm_mon + 1; out[18] = year % 100; out[19] = year / 100;
  } else {
    out[12] = 0; out[13] = 0; out[14] = 0; out[15] = 0; out[16] = 1; out[17] = 1; out[18] = 26; out[19] = 20;
  }
  for (int i = 0; i < 8; i++) out[20 + i] = (uint8_t)(_deviceId >> (8 * i));  // device id little-endian
  // 28..39 zera

  if (!aesEcb(_encKey, true, plain, out + 40, encLen)) return 0;

  // sign = md5(packet + SIGN_KEY)
  uint8_t tmp[352];
  size_t n = 40 + encLen;
  memcpy(tmp, out, n);
  memcpy(tmp + n, SIGN_KEY, strlen(SIGN_KEY));
  md5(tmp, n + strlen(SIGN_KEY), out + n);
  return total;
}

bool MideaLan::decodeV2(const uint8_t *pkt, size_t len, uint8_t *frame, size_t cap, size_t &frameLen) {
  if (len < 6 + 16 || pkt[0] != 0x5A || pkt[1] != 0x5A) return false;
  size_t plen = (size_t)pkt[4] | ((size_t)pkt[5] << 8);
  if (plen > len || plen < 40 + 16 + 16) return false;
  size_t encLen = plen - 40 - 16;
  if (encLen % 16 || encLen > 256 || encLen > cap + 16) return false;

  uint8_t tmp[352];
  size_t n = plen - 16;
  if (n + strlen(SIGN_KEY) > sizeof(tmp)) return false;
  memcpy(tmp, pkt, n);
  memcpy(tmp + n, SIGN_KEY, strlen(SIGN_KEY));
  uint8_t sig[16];
  md5(tmp, n + strlen(SIGN_KEY), sig);
  if (!constEq(sig, pkt + n, 16)) {
    DBG("[midea] v2 md5 mismatch\n");
    return false;
  }

  uint8_t plain[256];
  if (!aesEcb(_encKey, false, pkt + 40, plain, encLen)) return false;
  uint8_t pad = plain[encLen - 1];
  if (pad < 1 || pad > 16 || pad > encLen) return false;
  frameLen = encLen - pad;
  if (frameLen > cap) return false;
  memcpy(frame, plain, frameLen);
  return true;
}

// ---------- V3 (8370) ----------
size_t MideaLan::encodeV3Request(const uint8_t *data, size_t len, uint8_t *out, size_t cap) {
  size_t rem = (len + 2) % 16;
  size_t pad = rem ? 16 - rem : 0;
  size_t length = len + pad + 32;
  size_t total = 6 + 2 + len + pad + 32;
  if (cap < total || len + pad + 2 > 320) return 0;

  out[0] = 0x83; out[1] = 0x70;
  out[2] = (length >> 8) & 0xFF; out[3] = length & 0xFF;
  out[4] = 0x20;
  out[5] = (uint8_t)((pad << 4) | 0x6);  // ENCRYPTED_REQUEST

  uint8_t plain[336];
  plain[0] = (_packetId >> 8) & 0xFF;
  plain[1] = _packetId & 0xFF;
  memcpy(plain + 2, data, len);
  for (size_t i = 0; i < pad; i++) plain[2 + len + i] = (uint8_t)esp_random();
  size_t plainLen = 2 + len + pad;

  uint8_t hashIn[6 + 336];
  memcpy(hashIn, out, 6);
  memcpy(hashIn + 6, plain, plainLen);
  uint8_t hash[32];
  sha256(hashIn, 6 + plainLen, hash);

  if (!aesCbc(_localKey, 32, true, plain, out + 6, plainLen)) return 0;
  memcpy(out + 6 + plainLen, hash, 32);
  return total;
}

bool MideaLan::decodeV3Encrypted(const uint8_t *pkt, size_t len, uint8_t *data, size_t cap, size_t &dataLen) {
  if (len < 6 + 16 + 32) return false;
  size_t encLen = len - 6 - 32;
  if (encLen % 16 || encLen > 336) return false;

  uint8_t plain[336];
  if (!aesCbc(_localKey, 32, false, pkt + 6, plain, encLen)) return false;

  uint8_t hashIn[6 + 336];
  memcpy(hashIn, pkt, 6);
  memcpy(hashIn + 6, plain, encLen);
  uint8_t hash[32];
  sha256(hashIn, 6 + encLen, hash);
  if (!constEq(hash, pkt + len - 32, 32)) {
    DBG("[midea] v3 sha256 mismatch\n");
    return false;
  }

  size_t pad = pkt[5] >> 4;
  if (encLen < 2 + pad) return false;
  dataLen = encLen - 2 - pad;
  if (dataLen > cap) return false;
  memcpy(data, plain + 2, dataLen);
  return true;
}

bool MideaLan::sendHandshake() {
  uint8_t pkt[6 + 2 + 128];
  size_t n = 0;
  pkt[n++] = 0x83; pkt[n++] = 0x70;
  pkt[n++] = (_tokenLen >> 8) & 0xFF; pkt[n++] = _tokenLen & 0xFF;
  pkt[n++] = 0x20;
  pkt[n++] = 0x00;  // HANDSHAKE_REQUEST
  pkt[n++] = (_packetId >> 8) & 0xFF; pkt[n++] = _packetId & 0xFF;
  memcpy(pkt + n, _token, _tokenLen);
  n += _tokenLen;
  bool ok = writeAll(pkt, n);
  _packetId = (_packetId + 1) & 0xFFF;
  return ok;
}

bool MideaLan::receiveHandshake() {
  uint8_t pkt[MAX_PACKET];
  size_t len;
  if (!receiveV3Packet(pkt, sizeof(pkt), len, 3000)) return false;
  uint8_t type = pkt[5] & 0xF;
  if (type != 0x1) {  // HANDSHAKE_RESPONSE
    Serial.printf("[midea] handshake: nieoczekiwany typ pakietu 0x%X (zly token/key?)\n", type);
    return false;
  }
  // payload po 6 B nagłówka: 2 B id + 64 B danych
  if (len != 6 + 2 + 64) {
    Serial.printf("[midea] handshake: zla dlugosc %u\n", (unsigned)len);
    return false;
  }
  const uint8_t *data = pkt + 8;
  uint8_t dec[32];
  if (!aesCbc(_key, 32, false, data, dec, 32)) return false;
  uint8_t h[32];
  sha256(dec, 32, h);
  if (!constEq(h, data + 32, 32)) {
    Serial.println("[midea] handshake: SHA256 sie nie zgadza (zly klucz?)");
    return false;
  }
  for (int i = 0; i < 32; i++) _localKey[i] = dec[i] ^ _key[i];
  return true;
}

bool MideaLan::connectAndAuth() {
  disconnect();
  _packetId = 0;
  if (!_client.connect(_ip, _port, 5000)) {
    Serial.println("[midea] polaczenie TCP nieudane");
    return false;
  }
  _client.setNoDelay(true);
  if (!sendHandshake() || !receiveHandshake()) {
    disconnect();
    return false;
  }
  _authed = true;
  _authAt = millis();
  DBG("[midea] auth OK\n");
  delay(1000);  // jak w msmart-ng: chwila przerwy przed kolejnymi komendami
  return true;
}

bool MideaLan::sendFrame(const uint8_t *frame, size_t len) {
  if (!_authed || !_client.connected()) return false;
  uint8_t v2[320];
  size_t n2 = encodeV2(frame, len, v2, sizeof(v2));
  if (!n2) return false;
  dbgHex("v2", v2, n2);
  uint8_t v3[MAX_PACKET];
  size_t n3 = encodeV3Request(v2, n2, v3, sizeof(v3));
  if (!n3) return false;
  dbgHex("tx", v3, n3);  // Nie loguj pakietu handshake z tokenem.
  bool ok = writeAll(v3, n3);
  _packetId = (_packetId + 1) & 0xFFF;
  return ok;
}

bool MideaLan::receiveFrame(uint8_t *out, size_t cap, size_t &outLen, uint32_t timeoutMs) {
  if (!_authed) return false;
  uint8_t pkt[MAX_PACKET];
  size_t len;
  if (!receiveV3Packet(pkt, sizeof(pkt), len, timeoutMs)) return false;
  uint8_t type = pkt[5] & 0xF;
  if (type == 0xF) {
    Serial.println("[midea] dongiel zwrocil pakiet bledu");
    disconnect();
    return false;
  }
  if (type != 0x3) {
    DBG("[midea] pomijam pakiet typu 0x%X\n", type);
    return false;
  }
  uint8_t v2[320];
  size_t v2len;
  if (!decodeV3Encrypted(pkt, len, v2, sizeof(v2), v2len)) return false;
  dbgHex("v2rx", v2, v2len);
  return decodeV2(v2, v2len, out, cap, outLen);
}
