// Mostek SUPLA <-> klimatyzator Midea/MDV (lokalnie przez WiFi dongla, protokół V3)
// XIAO ESP32-C6, SuplaDevice 26.12, Arduino-ESP32 3.x.
//
// Kanały SUPLA:  0 = termostat HVAC (klimatyzator),  1 = temperatura w pomieszczeniu,
//                2 = temperatura zewnętrzna.
// Regulacją temperatury zajmuje się sam klimatyzator; HVAC w SUPLA jest "pilotem" (tryb + nastawa).
//
// Komunikacja z donglem (blokująca, do kilku sekund) działa w osobnym zadaniu FreeRTOS,
// żeby nie zatrzymywać pętli SUPLA.

#include <SuplaDevice.h>
#include <supla/storage/eeprom.h>
#include <supla/network/esp_wifi.h>
#include <supla/device/status_led.h>
#include <supla/storage/littlefs_config.h>
#include <supla/network/esp_web_server.h>
#include <supla/network/html/device_info.h>
#include <supla/network/html/protocol_parameters.h>
#include <supla/network/html/status_led_parameters.h>
#include <supla/network/html/wifi_parameters.h>
#include <supla/network/html/time_parameters.h>
#include <supla/network/html/hvac_parameters.h>
#include <supla/control/hvac_base.h>
#include <supla/control/output_interface.h>
#include <supla/control/button.h>
#include <supla/clock/clock.h>
#include <supla/sensor/virtual_thermometer.h>

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <time.h>

#include "AcConfig.h"
#include "AcMapping.h"
#include "MideaAcClient.h"
#include "secrets.h"  // AC_IP, AC_PORT, AC_ID, AC_TOKEN_HEX, AC_KEY_HEX

// --- piny XIAO ESP32-C6 (sprawdź w razie potrzeby) ---
#define CFG_BUTTON_GPIO 9    // przycisk BOOT
#define STATUS_LED_GPIO 15   // dioda użytkownika (zapalana stanem niskim)

#define REFRESH_PERIOD_MS 10000   // jak często odpytywać klimatyzator
#define SYNC_PERIOD_MS 300        // jak często synchronizować SUPLA <-> AC
#define CMD_TIMEOUT_MS 40000      // po tym czasie przestajemy czekać na wykonanie komendy

Supla::ESPWifi wifi;
Supla::Eeprom eeprom;
Supla::LittleFsConfig configSupla;
Supla::EspWebServer suplaServer;

// "Wyjście" termostatu, które nic nie robi: regulację robi sam klimatyzator.
class NullOutput : public Supla::Control::OutputInterface {
 public:
  int getOutputValue() const override { return value; }
  void setOutputValue(int v) override { value = v; }
  bool isOnOffOnly() const override { return true; }

 private:
  int value = 0;
};

static Supla::Control::HvacBase *hvac = nullptr;
static Supla::Sensor::VirtualThermometer *tIndoor = nullptr;
static Supla::Sensor::VirtualThermometer *tOutdoor = nullptr;

// ---------------- zadanie komunikacji z klimatyzatorem ----------------
static MideaLan gLan;
static MideaAcClient gAc(gLan);

struct AcCmd {
  bool pending = false;
  uint32_t id = 0;
  bool hasPower = false, power = false;
  bool hasMode = false;
  uint8_t mode = 0;
  bool hasTemp = false;
  float temp = 0;
};

static SemaphoreHandle_t gMutex;
static AcCmd gCmd;                 // oczekująca komenda (chroniona gMutex)
static midea::AcState gSnap;       // ostatni stan z AC (chroniony gMutex)
static bool gOnline = false;
static uint32_t gSnapSeq = 0;      // rośnie przy każdej publikacji stanu
static uint32_t gDoneId = 0;       // id ostatnio wykonanej komendy

static void publishSnapshot(bool ok, uint32_t doneId) {
  xSemaphoreTake(gMutex, portMAX_DELAY);
  gSnap = gAc.state;
  gOnline = ok && gAc.state.valid;
  if (doneId) gDoneId = doneId;
  gSnapSeq++;
  xSemaphoreGive(gMutex);
}

static void acTask(void *) {
  uint32_t lastRefresh = 0;
  for (;;) {
    AcCmd c;
    bool have = false;
    xSemaphoreTake(gMutex, portMAX_DELAY);
    const bool online = gOnline;
    if (gCmd.pending) {
      c = gCmd;
      gCmd.pending = false;
      have = true;
    }
    xSemaphoreGive(gMutex);

    if (have) {
      bool ok = false;
      // Po utracie łączności najpierw pobierz zmiany wprowadzone pilotem.
      if (online || gAc.refresh()) {
        midea::AcState d = gAc.state;
        if (c.hasPower) d.power_on = c.power;
        if (c.hasMode) d.mode = c.mode;
        if (c.hasTemp) d.target_temperature = c.temp;
        ok = gAc.apply(d);
        Serial.printf("[ac] komenda #%u: power=%d mode=%u temp=%.1f -> %s\n", (unsigned)c.id, d.power_on, d.mode,
                      d.target_temperature, ok ? "OK" : "BLAD");
      }
      lastRefresh = millis();
      publishSnapshot(ok, c.id);
    } else if (lastRefresh == 0 || millis() - lastRefresh > REFRESH_PERIOD_MS) {
      bool ok = gAc.refresh();
      lastRefresh = millis();
      if (!ok) Serial.println("[ac] odczyt stanu nieudany");
      publishSnapshot(ok, 0);
    }
    vTaskDelay(pdMS_TO_TICKS(100));
  }
}

static void queueCommand(const AcCmd &c) {
  xSemaphoreTake(gMutex, portMAX_DELAY);
  gCmd = c;
  gCmd.pending = true;
  xSemaphoreGive(gMutex);
}

// ---------------- synchronizacja SUPLA <-> AC ----------------
static bool gInit = false;
static int gSupMode = -1, gSupHeat = 0, gSupCool = 0;  // ostatnie uzgodnione nastawy po stronie SUPLA
static uint32_t gSeenSeq = 0;
static uint32_t gQueuedId = 0;
static uint32_t gQueuedAtMs = 0;

static void readSupla(int &mode, int &heat, int &cool) {
  mode = hvac->getMode();
  heat = hvac->getTemperatureSetpointHeat();
  cool = hvac->getTemperatureSetpointCool();
}

// SUPLA -> klimatyzator
static void pushToAc(int mode, int heat, int cool, const midea::AcState &ac, bool force) {
  AcCmd c;
  if (mode == SUPLA_HVAC_MODE_OFF) {
    if (!ac.power_on && !force) return;  // już wyłączony
    c.hasPower = true;
    c.power = false;
  } else {
    uint8_t am;
    if (!acmap::suplaToAcMode(mode, am)) return;  // NOT_SET / komendy - ignoruj
    float t = 0;
    bool hasT = acmap::suplaTargetForAc(mode, heat, cool, t);
    // Wysyłamy tylko, jeśli coś się faktycznie różni lub stan może być nieaktualny
    bool differs = force || !ac.power_on || ac.mode != am || (hasT && fabsf(ac.target_temperature - t) > 0.01f);
    if (!differs) return;
    c.hasPower = true;
    c.power = true;
    c.hasMode = true;
    c.mode = am;
    if (hasT) {
      c.hasTemp = true;
      c.temp = t;
    }
  }
  if (++gQueuedId == 0) ++gQueuedId;  // 0 oznacza odczyt bez komendy
  c.id = gQueuedId;
  gQueuedAtMs = millis();
  queueCommand(c);
  Serial.printf("[sync] SUPLA -> AC: tryb SUPLA=%d heat=%d cool=%d (komenda #%u)\n", mode, heat, cool, (unsigned)c.id);
}

// klimatyzator -> SUPLA
static void pullFromAc(const midea::AcState &s) {
  int newMode = acmap::acToSuplaMode(s);
  int curMode = hvac->getMode();
  if (newMode != curMode) hvac->setTargetMode(newMode);

  int t = (int)lroundf(s.target_temperature * 100.0f);
  int heat = hvac->getTemperatureSetpointHeat();
  int cool = hvac->getTemperatureSetpointCool();
  switch (newMode) {
    case SUPLA_HVAC_MODE_HEAT:
      if (heat != t) hvac->setTemperatureSetpointHeat(t);
      break;
    case SUPLA_HVAC_MODE_COOL:
      if (cool != t) hvac->setTemperatureSetpointCool(t);
      break;
    case SUPLA_HVAC_MODE_HEAT_COOL: {
      bool known = acmap::isSet(heat) && acmap::isSet(cool);
      if (!known || abs((heat + cool) / 2 - t) >= 50) {
        int nh = t - 100, nc = t + 100;  // pasmo +-1 °C wokół temperatury AC
        if (known && nc < cool) {  // obniżamy: najpierw grzanie
          hvac->setTemperatureSetpointHeat(nh);
          hvac->setTemperatureSetpointCool(nc);
        } else {
          hvac->setTemperatureSetpointCool(nc);
          hvac->setTemperatureSetpointHeat(nh);
        }
      }
      break;
    }
    default: break;
  }
}

static void syncTick() {
  static uint32_t lastTick = 0;
  if (!hvac || millis() - lastTick < SYNC_PERIOD_MS) return;
  lastTick = millis();

  midea::AcState s;
  bool online;
  uint32_t seq, doneId;
  xSemaphoreTake(gMutex, portMAX_DELAY);
  s = gSnap;
  online = gOnline;
  seq = gSnapSeq;
  doneId = gDoneId;
  xSemaphoreGive(gMutex);

  bool newSnapshot = (seq != gSeenSeq);
  gSeenSeq = seq;

  // Temperatury (przy braku połączenia: -275 = "niedostępna")
  if (newSnapshot) {
    tIndoor->setValue(online && s.indoor_valid ? s.indoor_temperature : -275.0);
    tOutdoor->setValue(online && s.outdoor_valid ? s.outdoor_temperature : -275.0);
  }

  if (!s.valid) return;  // jeszcze nie znamy stanu AC

  int mode, heat, cool;
  readSupla(mode, heat, cool);

  if (!gInit) {  // pierwszy odczyt: stan AC jest wzorcem
    if (!online) return;
    pullFromAc(s);
    readSupla(gSupMode, gSupHeat, gSupCool);
    gInit = true;
    Serial.printf("[sync] start: SUPLA tryb=%d heat=%d cool=%d\n", gSupMode, gSupHeat, gSupCool);
    return;
  }

  bool waiting = (doneId != gQueuedId) && (millis() - gQueuedAtMs < CMD_TIMEOUT_MS);

  if (mode != gSupMode || heat != gSupHeat || cool != gSupCool) {  // zmiana po stronie SUPLA
    // Nastawy tylko w pełnych stopniach (kierunek zmiany decyduje o zaokrągleniu)
    int nh = acmap::wholeDegree(heat, gSupHeat);
    int nc = acmap::wholeDegree(cool, gSupCool);
    if (nh != heat) hvac->setTemperatureSetpointHeat(nh);
    if (nc != cool) hvac->setTemperatureSetpointCool(nc);
    if (nh != heat || nc != cool) readSupla(mode, heat, cool);  // HvacBase mógł skorygować drugą nastawę
    gSupMode = mode; gSupHeat = heat; gSupCool = cool;
    pushToAc(mode, heat, cool, s, !online || doneId != gQueuedId);
    return;
  }

  if (newSnapshot && online && !waiting) {  // zmiana po stronie AC (pilot, aplikacja Midea)
    pullFromAc(s);
    readSupla(gSupMode, gSupHeat, gSupCool);  // zaakceptuj skutki naszej własnej zmiany
  }
}

// ---------------- setup / loop ----------------
void setup() {
  Serial.begin(115200);

  new Supla::Clock;
  new Supla::Html::DeviceInfo(&SuplaDevice);
  new Supla::Html::WifiParameters;
  new Supla::Html::ProtocolParameters;
  new Supla::Html::StatusLedParameters;
  new Supla::Html::TimeParameters(&SuplaDevice);
  new Supla::Device::StatusLed(STATUS_LED_GPIO, true);  // dioda zapalana stanem niskim
  eeprom.setStateSavePeriod(5000);

  // Kanał 0: termostat HVAC
  hvac = new Supla::Control::HvacBase(new NullOutput);
  new Supla::Html::HvacParameters(hvac);
  // Kanały 1-2: temperatury z klimatyzatora
  tIndoor = new Supla::Sensor::VirtualThermometer;
  tOutdoor = new Supla::Sensor::VirtualThermometer;
  tIndoor->setValue(-275.0);
  tOutdoor->setValue(-275.0);

  hvac->setMainThermometerChannelNo(1);
  // Funkcja kanału: grzanie+chłodzenie (stosowana tylko przy pierwszym uruchomieniu, potem z flash)
  hvac->getChannel()->setDefault(SUPLA_CHANNELFNC_HVAC_THERMOSTAT_HEAT_COOL);
  hvac->setHeatingAndCoolingSupported(true);
  hvac->setHeatCoolSupported(true);
  hvac->setFanSupported(true);
  hvac->setDrySupported(true);
  hvac->setTemperatureRoomMin(1700);  // zakres klimatyzatora: 17..30 °C
  hvac->setTemperatureRoomMax(3000);
  hvac->setButtonTemperatureStep(100);  // krok 1 °C

  auto cfgButton = new Supla::Control::Button(CFG_BUTTON_GPIO, true, true);
  cfgButton->configureAsConfigButton(&SuplaDevice);

  SuplaDevice.setName("MDV2Supla");
  SuplaDevice.setInitialMode(Supla::InitialMode::StartInCfgMode);

  // Klient Midea
  gAc.setBeep(true);  // klimatyzator ma pikać po komendzie z aplikacji, tak jak po pilocie
  configTime(0, 0, "pool.ntp.org");
  uint8_t token[64], key[32];
  IPAddress ip;
  if (!ip.fromString(AC_IP)) {
    Serial.println("[ac] Niepoprawny adres AC_IP");
  } else if (!acconfig::decodeHex(AC_TOKEN_HEX, token) || !acconfig::decodeHex(AC_KEY_HEX, key) ||
             !gLan.begin(ip, AC_PORT, AC_ID, token, sizeof(token), key, sizeof(key))) {
    Serial.println("[ac] Oczekiwano 128 znakow HEX dla tokena i 64 dla klucza");
  } else {
    gMutex = xSemaphoreCreateMutex();
    if (!gMutex) {
      Serial.println("[ac] Nie udalo sie utworzyc mutexu");
    } else if (xTaskCreate(acTask, "midea", 10240, nullptr, 1, nullptr) != pdPASS) {
      vSemaphoreDelete(gMutex);
      gMutex = nullptr;
      Serial.println("[ac] Nie udalo sie uruchomic zadania");
    }
  }

  SuplaDevice.begin(21);  // termostat wymaga protokołu >= 21
}

void loop() {
  SuplaDevice.iterate();
  if (gMutex) syncTick();
}
