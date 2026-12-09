// Rover firmware: ESP32-S3 between a Quectel LG290P and the phone.
//
//   LG290P --UART NMEA--> ESP32 --BLE notify--> phone          (docs/ble-protocol.md)
//   LG290P <--UART RTCM-- ESP32 <--NTRIP over the phone's Wi-Fi hotspot-- caster
//                         ESP32 <--BLE write (Corrections)-- phone   (relay fallback)
//                         ESP32 <--HTTP + WebSocket /rover-- phone browser over the hotspot
//                                                            (docs/wifi-protocol.md)
//
// All the parsing and decisions live in lib/pmcore, which is also built and
// tested on a PC. This file only wires it to the radio, the UART and flash.
//
// Tasks:
//   loop()      UART in, NMEA notifications out, Status once a second, saving settings
//   ntripTask   the NTRIP client (its connect can block for seconds)
//   webTask     Wi-Fi (hotspot, setup network, mDNS) and the web server
//   NimBLE host callbacks for writes to Corrections and Settings
// One mutex (coreLock) guards RoverCore and every RTCM write to the UART, so
// corrections from three places never interleave mid-chunk.

#include <Arduino.h>
#include <DNSServer.h>
#include <ESPmDNS.h>
#include <NimBLEDevice.h>
#include <Preferences.h>
#include <WiFi.h>

#include <atomic>
#include <string>

#if defined(CONFIG_NIMBLE_CPP_IDF)
#include "host/ble_gatt.h"
#else
#include "nimble/nimble/host/include/host/ble_gatt.h"
#endif

#include "chunker.h"
#include "ntrip.h"
#include "rover_core.h"
#include "settings.h"
#include "setup_page.h"
#include "status.h"
#include "web_assets.h"  // generated before each build by tools/pio_embed_web.py
#include "web_server.h"

// ---- wiring (change to match the board) ----
#ifndef GNSS_RX_PIN
#define GNSS_RX_PIN 18  // ESP32 RX  <- LG290P TXD1
#endif
#ifndef GNSS_TX_PIN
#define GNSS_TX_PIN 17  // ESP32 TX  -> LG290P RXD1
#endif
#ifndef GNSS_BAUD
#define GNSS_BAUD 460800  // LG290P factory default
#endif

static const char* kServiceUuid = "7aa4c24e-0000-468a-ae24-e8dd6aa3ac72";
static const char* kPositionUuid = "7aa4c24e-0001-468a-ae24-e8dd6aa3ac72";
static const char* kCorrectionsUuid = "7aa4c24e-0002-468a-ae24-e8dd6aa3ac72";
static const char* kStatusUuid = "7aa4c24e-0003-468a-ae24-e8dd6aa3ac72";
static const char* kSettingsUuid = "7aa4c24e-0004-468a-ae24-e8dd6aa3ac72";

static HardwareSerial& gnss = Serial1;

static SemaphoreHandle_t coreLock;      // RoverCore and RTCM writes to the UART
static SemaphoreHandle_t settingsLock;  // the settings editor and snapshot
static pm::RoverCore core;
static pm::SettingsEditor editor;
static pm::Settings active;             // what Wi-Fi and NTRIP are using now
static std::atomic<uint32_t> settingsGeneration{0};
static std::atomic<bool> applyPending{false};

static NimBLEServer* server;
static NimBLECharacteristic* positionChr;
static NimBLECharacteristic* statusChr;
static NimBLECharacteristic* settingsChr;
static std::atomic<uint16_t> phoneConn{BLE_HS_CONN_HANDLE_NONE};
// The negotiated ATT MTU. 23 is what every link starts with. Never report 0 for
// Bluetooth: in the Status record 0 means "no limit" (WebSocket only).
static constexpr uint16_t kDefaultMtu = 23;
static std::atomic<uint16_t> phoneMtu{kDefaultMtu};

static char deviceName[16];   // PitchRTK-XXXX, from the MAC
static char setupSsid[24];    // PitchRTK-setup-XXXX
static constexpr const char* kHostname = "rover";  // rover.local
static std::atomic<bool> wifiRestart{false};
static std::atomic<bool> setupApOn{false};

static std::atomic<uint8_t> ntripState{0};
static std::atomic<uint8_t> ntripResult{0};
static std::atomic<uint16_t> ntripConnects{0};

struct Lock {
  explicit Lock(SemaphoreHandle_t m) : m_(m) { xSemaphoreTake(m_, portMAX_DELAY); }
  ~Lock() { xSemaphoreGive(m_); }
  SemaphoreHandle_t m_;
};

// ---- settings in flash ----

static pm::Settings loadSettings() {
  Preferences p;
  pm::Settings s;
  if (!p.begin("pmrtk", true)) return s;
  // Run every value through the same checks as a Bluetooth write, so a corrupt
  // flash entry can never turn into a bad request to the caster.
  auto take = [&](const char* nvsKey, const char* key) {
    if (p.isKey(nvsKey)) pm::setSetting(s, key, p.getString(nvsKey, "").c_str());
  };
  take("ssid", "ssid");
  take("wpass", "pass");
  take("host", "host");
  take("port", "port");
  take("mount", "mount");
  take("user", "user");
  take("cpass", "ntrippass");
  take("ver", "ntrip");
  take("gga", "gga");
  p.end();
  return s;
}

static void saveSettings(const pm::Settings& s) {
  Preferences p;
  if (!p.begin("pmrtk", false)) return;
  p.clear();
  p.putString("ssid", s.ssid.c_str());
  p.putString("wpass", s.wifiPass.c_str());
  p.putString("host", s.host.c_str());
  p.putString("port", String(s.port));
  p.putString("mount", s.mount.c_str());
  p.putString("user", s.user.c_str());
  p.putString("cpass", s.casterPass.c_str());
  p.putString("ver", String(s.ntripVersion));
  p.putString("gga", s.sendGga ? "1" : "0");
  p.end();
}

// ---- Wi-Fi ----

// Joins the phone's hotspot. If no hotspot is set, or it cannot be joined
// within a minute, the rover also starts its own open setup network with a
// setup page at http://192.168.4.1/setup (docs/wifi-protocol.md).
class WifiManager {
 public:
  static constexpr uint32_t kGiveUpMs = 60000;     // then the setup network comes on
  static constexpr uint32_t kSetupStaysMs = 60000;  // after joining, so the setup page shows the address
  static constexpr uint32_t kGraceMs = 20000;      // a join attempt is never cut shorter than this
  static constexpr uint32_t kRetryMs = 10000;

  void start(const pm::Settings& s, uint32_t now) {
    s_ = s;
    WiFi.persistent(false);  // the settings live in our own NVS namespace
    WiFi.setAutoReconnect(false);
    WiFi.disconnect(false);
    tries_ = false;
    joinStarted_ = now;
    if (!s_.wifiReady()) {
      Serial.println("Wi-Fi: no hotspot set");
      startSetup();
      return;
    }
    WiFi.mode(setup_ ? WIFI_AP_STA : WIFI_STA);
    // Modem sleep must stay on while Bluetooth runs (the radio is shared).
    WiFi.setSleep(true);
    join(now);
  }

  void loop(uint32_t now) {
    if (setup_) dns_.processNextRequest();
    bool up = WiFi.status() == WL_CONNECTED;
    if (up && !wasUp_) {
      upSince_ = now;
      Serial.printf("Wi-Fi: joined, rover page at http://%s/ or http://%s.local/\n",
                    WiFi.localIP().toString().c_str(), kHostname);
    }
    if (!up && wasUp_) {
      joinStarted_ = now;  // lost the hotspot: give it another minute
      Serial.println("Wi-Fi: lost the hotspot");
    }
    wasUp_ = up;
    if (!s_.wifiReady()) return;
    if (up) {
      if (setup_ && now - upSince_ > kSetupStaysMs) stopSetup();
      return;
    }
    if (!setup_ && now - joinStarted_ > kGiveUpMs) {
      Serial.println("Wi-Fi: could not join the hotspot in 60 s");
      startSetup();
    }
    if (!setup_) return;
    // Looking for the hotspot means hopping channels, which can knock a phone
    // off the setup network mid-form. So look only while nobody is on it, or
    // just after new settings were saved.
    bool someone = WiFi.softAPgetStationNum() > 0;
    if (someone && tries_ && now - lastTry_ > kGraceMs) {
      WiFi.setAutoReconnect(false);
      WiFi.disconnect(false);
      tries_ = false;
    } else if (!someone && !tries_ && now - lastTry_ > kRetryMs) {
      join(now);
    }
  }

 private:
  void join(uint32_t now) {
    WiFi.setAutoReconnect(true);
    WiFi.begin(s_.ssid.c_str(), s_.wifiPass.empty() ? nullptr : s_.wifiPass.c_str());
    Serial.printf("Wi-Fi: joining \"%s\"\n", s_.ssid.c_str());  // never the password
    tries_ = true;
    lastTry_ = now;
  }

  void startSetup() {
    if (setup_) return;
    const IPAddress ip(192, 168, 4, 1);
    WiFi.mode(s_.wifiReady() ? WIFI_AP_STA : WIFI_AP);
    WiFi.softAPConfig(ip, ip, IPAddress(255, 255, 255, 0));
    WiFi.softAP(setupSsid);  // open, so any phone can join: see docs/wifi-protocol.md
    dns_.start(53, "*", ip);  // every name points here, so phones show the setup page
    setup_ = true;
    setupApOn = true;
    Serial.printf("Wi-Fi: setup network \"%s\" on, setup page http://192.168.4.1/setup\n", setupSsid);
  }

  void stopSetup() {
    dns_.stop();
    WiFi.softAPdisconnect(true);
    WiFi.mode(WIFI_STA);
    setup_ = false;
    setupApOn = false;
    Serial.println("Wi-Fi: setup network off");
  }

  pm::Settings s_;
  DNSServer dns_;
  bool setup_ = false, tries_ = false, wasUp_ = false;
  uint32_t joinStarted_ = 0, upSince_ = 0, lastTry_ = 0;
};

static pm::WifiState wifiState(bool wifiSet) {
  if (!wifiSet) return pm::WifiState::NotSet;
  return WiFi.status() == WL_CONNECTED ? pm::WifiState::Connected : pm::WifiState::Connecting;
}

// ---- NTRIP over Wi-Fi ----

class WifiLink : public pm::TcpLink {
 public:
  bool connect(const char* host, uint16_t port, uint32_t timeoutMs) override {
    client_.stop();
    return client_.connect(host, port, static_cast<int32_t>(timeoutMs)) == 1;
  }
  int read(uint8_t* buf, size_t max) override {
    int avail = client_.available();
    if (avail > 0) {
      int n = client_.read(buf, max < static_cast<size_t>(avail) ? max : static_cast<size_t>(avail));
      return n > 0 ? n : 0;
    }
    return client_.connected() ? 0 : -1;
  }
  bool write(const uint8_t* data, size_t len) override { return client_.write(data, len) == len; }
  void close() override { client_.stop(); }

 private:
  WiFiClient client_;
};

static void ntripTask(void*) {
  WifiLink link;
  pm::NtripClient client(
      link,
      [](const uint8_t* d, size_t n) {
        Lock l(coreLock);
        if (core.onRtcm(d, n, true, millis())) gnss.write(d, n);
      },
      [](std::string& out) {
        Lock l(coreLock);
        return core.latestGga(out, millis());
      },
      [](const std::string& msg) { Serial.println(msg.c_str()); });
  uint32_t seen = UINT32_MAX;
  for (;;) {
    uint32_t now = millis();
    uint32_t gen = settingsGeneration.load();
    if (gen != seen) {
      pm::Settings s;
      {
        Lock l(settingsLock);
        s = active;
      }
      client.configure(s, now);
      seen = gen;
    }
    client.setNetworkUp(WiFi.status() == WL_CONNECTED, now);
    client.loop(now);
    ntripState = static_cast<uint8_t>(client.state());
    ntripResult = static_cast<uint8_t>(client.lastResult());
    ntripConnects = client.connects();
    vTaskDelay(pdMS_TO_TICKS(10));
  }
}

// ---- Bluetooth ----

class ServerEvents : public NimBLEServerCallbacks {
  void onConnect(NimBLEServer* s, NimBLEConnInfo& info) override {
    phoneConn = info.getConnHandle();
    phoneMtu = kDefaultMtu;
    // Ask for the biggest packets (docs/ble-protocol.md, "MTU"). Most Android
    // phones ask too; whichever goes first wins and onMTUChange reports it.
    ble_gattc_exchange_mtu(info.getConnHandle(), nullptr, nullptr);
    // 7.5 to 15 ms connection interval: plenty for 10 Hz NMEA.
    s->updateConnParams(info.getConnHandle(), 6, 12, 0, 400);
    Serial.println("BLE: phone connected");
  }
  void onDisconnect(NimBLEServer*, NimBLEConnInfo&, int reason) override {
    phoneConn = BLE_HS_CONN_HANDLE_NONE;
    phoneMtu = kDefaultMtu;
    Serial.printf("BLE: phone disconnected (%d)\n", reason);
    NimBLEDevice::startAdvertising();
  }
  void onMTUChange(uint16_t mtu, NimBLEConnInfo&) override {
    phoneMtu = mtu < kDefaultMtu ? kDefaultMtu : mtu;
    Serial.printf("BLE: MTU %u\n", mtu);
  }
};

class CorrectionsEvents : public NimBLECharacteristicCallbacks {
  void onWrite(NimBLECharacteristic* c, NimBLEConnInfo&) override {
    NimBLEAttValue v = c->getValue();
    Lock l(coreLock);
    if (core.onRtcm(v.data(), v.size(), false, millis())) gnss.write(v.data(), v.size());
  }
};

class SettingsEvents : public NimBLECharacteristicCallbacks {
  void onWrite(NimBLECharacteristic* c, NimBLEConnInfo&) override {
    NimBLEAttValue v = c->getValue();
    std::vector<std::string> replies;
    {
      Lock l(settingsLock);
      editor.feed(v.data(), v.size());
      replies = editor.takeReplies();
      if (editor.takeApplied()) applyPending = true;
    }
    // Replies name the key only. Never the value.
    for (auto& r : replies) c->notify(reinterpret_cast<const uint8_t*>(r.data()), r.size());
  }
  void onRead(NimBLECharacteristic* c, NimBLEConnInfo&) override {
    std::string text;
    {
      Lock l(settingsLock);
      text = pm::describeSettings(editor.saved());  // secrets show as "set" or "unset"
    }
    if (WiFi.status() == WL_CONNECTED) text += std::string("ip=") + WiFi.localIP().toString().c_str() + "\n";
    c->setValue(reinterpret_cast<const uint8_t*>(text.data()), text.size());
  }
};

static void makeNames() {
  uint64_t mac = ESP.getEfuseMac();  // base MAC, low byte first
  unsigned a = static_cast<unsigned>((mac >> 32) & 0xFF), b = static_cast<unsigned>((mac >> 40) & 0xFF);
  snprintf(deviceName, sizeof(deviceName), "PitchRTK-%02X%02X", a, b);
  snprintf(setupSsid, sizeof(setupSsid), "PitchRTK-setup-%02X%02X", a, b);
}

static void startBle() {
  const char* name = deviceName;
  NimBLEDevice::init(name);
  NimBLEDevice::setMTU(517);
  server = NimBLEDevice::createServer();
  server->setCallbacks(new ServerEvents());
  NimBLEService* svc = server->createService(kServiceUuid);
  positionChr = svc->createCharacteristic(kPositionUuid, NIMBLE_PROPERTY::NOTIFY);
  NimBLECharacteristic* corr =
      svc->createCharacteristic(kCorrectionsUuid, NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_NR);
  corr->setCallbacks(new CorrectionsEvents());
  statusChr = svc->createCharacteristic(kStatusUuid, NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::NOTIFY);
  settingsChr = svc->createCharacteristic(kSettingsUuid,
                                          NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::NOTIFY);
  settingsChr->setCallbacks(new SettingsEvents());
  svc->start();
  NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
  adv->setName(name);
  adv->addServiceUUID(kServiceUuid);
  adv->enableScanResponse(true);
  adv->start();
  Serial.printf("BLE: advertising as %s\n", name);
}

// ---- main loop ----

static void sendNmea() {
  uint16_t conn = phoneConn;
  if (conn == BLE_HS_CONN_HANDLE_NONE) {
    Lock l(coreLock);
    core.outbox().clear();  // old positions are no use to a phone that connects later
    return;
  }
  size_t max = pm::notifyPayload(phoneMtu);
  uint8_t chunk[520];
  for (int i = 0; i < 16; i++) {
    size_t n;
    {
      Lock l(coreLock);
      n = core.outbox().peek(chunk, max);
    }
    if (!n) return;
    // notify() fails when the stack is out of buffers: keep the bytes and retry
    // on the next pass rather than lose half a sentence.
    if (!positionChr->notify(chunk, n, conn)) return;
    Lock l(coreLock);
    core.outbox().drop(n);
  }
}

static pm::StatusRecord currentStatus(uint32_t now) {
  pm::StatusRecord s;
  {
    Lock l(coreLock);
    core.fillStatus(s, now);
  }
  bool wifiSet;
  {
    Lock l(settingsLock);  // loop() replaces active while the web task reads it
    wifiSet = active.wifiReady();
    s.ntripVersion = active.casterReady() ? active.ntripVersion : 0;
  }
  s.wifi = wifiState(wifiSet);
  s.ntrip = static_cast<pm::NtripState>(ntripState.load());
  s.ntripResult = static_cast<pm::NtripResult>(ntripResult.load());
  s.ntripConnects = ntripConnects;
  return s;
}

static void sendStatus(bool force) {
  static uint32_t last = 0;
  static uint8_t lastFix = 0xFF;
  uint32_t now = millis();
  pm::StatusRecord s = currentStatus(now);
  if (!force && now - last < 1000 && s.fix == lastFix) return;
  last = now;
  lastFix = s.fix;
  s.mtu = phoneMtu;
  uint8_t packed[pm::kStatusSize];
  pm::packStatus(s, packed);
  statusChr->setValue(packed, sizeof(packed));
  if (phoneConn != BLE_HS_CONN_HANDLE_NONE) statusChr->notify(packed, sizeof(packed), phoneConn);
}

// ---- Wi-Fi and the web server ----

static const pm::WebAsset* findAsset(const std::string& path) {
  for (size_t i = 0; i < pm_web::kAssetCount; i++) {
    if (path == pm_web::kAssets[i].path) return &pm_web::kAssets[i];
  }
  return nullptr;
}

static void webTask(void*) {
  WifiManager wifi;
  {
    pm::Settings s;
    {
      Lock l(settingsLock);
      s = active;
    }
    wifi.start(s, millis());
  }
  if (MDNS.begin(kHostname)) MDNS.addService("http", "tcp", 80);

  pm::WebServer::Hooks h;
  h.asset = findAsset;
  h.rtcm = [](const uint8_t* d, size_t n) {
    Lock l(coreLock);
    if (core.onRtcm(d, n, false, millis())) gnss.write(d, n);
  };
  h.setupPage = [] {
    pm::Settings s;
    {
      Lock l(settingsLock);
      s = editor.saved();
    }
    return pm::setupPageHtml(s, {}, false);
  };
  h.setupPost = [](const std::map<std::string, std::string>& form) {
    pm::SetupResult r;
    {
      Lock l(settingsLock);
      r = pm::applySetupForm(editor.saved(), form);
      if (r.ok) {
        editor.reset(r.settings);  // loop() saves it and passes it on, as for "apply"
        applyPending = true;
      } else {
        r.settings = editor.saved();
      }
    }
    return pm::setupPageHtml(r.settings, r.messages, r.ok);
  };
  h.statusJson = [] {
    pm::StatusRecord st = currentStatus(millis());
    pm::WebStatus w;
    w.wifi = st.wifi;
    {
      Lock l(settingsLock);
      w.ssid = active.ssid;
    }
    if (WiFi.status() == WL_CONNECTED) w.ip = WiFi.localIP().toString().c_str();
    w.hostname = std::string(kHostname) + ".local";
    if (setupApOn) w.setupNetwork = setupSsid;
    w.ntrip = st.ntrip;
    w.ntripResult = st.ntripResult;
    w.fix = st.fix;
    w.sats = st.sats;
    w.rtcmBytes = st.rtcmBytes;
    return pm::statusJson(w);
  };
  h.log = [](const std::string& m) { Serial.println(m.c_str()); };
  h.notFoundRedirect = [] { return setupApOn ? std::string("http://192.168.4.1/setup") : std::string(); };
  pm::WebServer web(h);
  uint32_t lastStatus = 0;
  for (;;) {
    uint32_t now = millis();
    if (wifiRestart.exchange(false)) {
      pm::Settings s;
      {
        Lock l(settingsLock);
        s = active;
      }
      wifi.start(s, now);
    }
    wifi.loop(now);
    if (web.port() == 0 && !web.begin(80)) {
      vTaskDelay(pdMS_TO_TICKS(500));  // the network stack is not up yet
      continue;
    }
    web.loop(now);

    // NMEA: whole sentences, one text frame per pass, as the simulator sends.
    std::string text;
    {
      Lock l(coreLock);
      pm::Chunker& q = core.webOutbox();
      if (q.pending() && web.roverClients()) {
        text.resize(q.pending());
        text.resize(q.take(reinterpret_cast<uint8_t*>(&text[0]), text.size()));
      } else {
        q.clear();  // nobody listening: old positions are no use later
      }
    }
    if (!text.empty()) web.sendText(text);
    if (web.roverClients() && now - lastStatus >= 1000) {
      lastStatus = now;
      pm::StatusRecord st = currentStatus(now);
      st.mtu = 0;  // no packet limit on a WebSocket
      uint8_t packed[pm::kStatusSize];
      pm::packStatus(st, packed);
      web.sendBinary(packed, sizeof(packed));
    }
    vTaskDelay(pdMS_TO_TICKS(5));
  }
}

void setup() {
  Serial.begin(115200);
  coreLock = xSemaphoreCreateMutex();
  settingsLock = xSemaphoreCreateMutex();
  gnss.setRxBufferSize(8192);
  gnss.setTxBufferSize(4096);  // RTCM writes return at once instead of holding coreLock
  gnss.begin(GNSS_BAUD, SERIAL_8N1, GNSS_RX_PIN, GNSS_TX_PIN);

  active = loadSettings();
  editor.reset(active);
  Serial.printf("settings: Wi-Fi %s, caster %s\n", active.wifiReady() ? "set" : "not set",
                active.casterReady() ? "set" : "not set");

  makeNames();
  startBle();
  WiFi.setHostname(kHostname);  // also how it shows in the phone's hotspot device list
  settingsGeneration++;
  xTaskCreatePinnedToCore(webTask, "web", 10240, nullptr, 1, nullptr, 1);
  xTaskCreatePinnedToCore(ntripTask, "ntrip", 8192, nullptr, 1, nullptr, 1);
}

void loop() {
  uint8_t buf[512];
  uint32_t now = millis();
  int avail;
  int guard = 0;
  while ((avail = gnss.available()) > 0 && guard++ < 16) {
    size_t n = gnss.readBytes(buf, avail < static_cast<int>(sizeof(buf)) ? avail : sizeof(buf));
    {
      Lock l(coreLock);
      core.onUart(buf, n, now);
    }
    sendNmea();
  }
  sendNmea();
  sendStatus(false);

  if (applyPending.exchange(false)) {
    pm::Settings s;
    {
      Lock l(settingsLock);
      s = editor.saved();
    }
    bool wifiChanged = s.ssid != active.ssid || s.wifiPass != active.wifiPass;
    saveSettings(s);
    {
      Lock l(settingsLock);
      active = s;
    }
    settingsGeneration++;
    if (wifiChanged) wifiRestart = true;
    Serial.println("settings: saved");
    sendStatus(true);
  }
  delay(2);
}
