#include "WifiSetup.h"
#include "SetupPage.h"
#include <algorithm>

namespace {
constexpr const char* kPrefsNs     = "wifi";
constexpr const char* kKeySsid     = "ssid";
constexpr const char* kKeyPass     = "pass";
constexpr const char* kKeyPairing  = "pairing";  // "boot into pairing mode once"
constexpr uint32_t    kBlinkHalfMs = 250;        // 250 on + 250 off = 2 blinks per second

const char* wlStatusName(wl_status_t s) {
  switch (s) {
    case WL_NO_SSID_AVAIL:  return "network not found";
    case WL_CONNECT_FAILED: return "connect failed (wrong password?)";
    case WL_CONNECTION_LOST:return "connection lost";
    case WL_DISCONNECTED:   return "disconnected / timed out";
    case WL_IDLE_STATUS:    return "idle";
    default:                return "unknown";
  }
}

// Minimal JSON string escaping for SSIDs.
String jsonEscape(const String& s) {
  String out;
  out.reserve(s.length() + 8);
  for (size_t i = 0; i < s.length(); ++i) {
    const char c = s[i];
    if (c == '"' || c == '\\') { out += '\\'; out += c; }
    else if (static_cast<uint8_t>(c) < 0x20) {
      char buf[8];
      snprintf(buf, sizeof(buf), "\\u%04x", static_cast<uint8_t>(c));
      out += buf;
    } else out += c;
  }
  return out;
}
}  // namespace

const char* WifiSetup::stateName() const {
  switch (state_) {
    case State::Connecting: return "connecting";
    case State::Connected:  return "connected";
    case State::Pairing:    return "pairing mode";
    case State::Offline:    return "offline";
  }
  return "?";
}

void WifiSetup::setLed(bool on) {
  digitalWrite(cfg_.ledPin, (on != cfg_.ledActiveLow) ? HIGH : LOW);
}

void WifiSetup::begin(const Config& cfg) {
  cfg_ = cfg;
  pinMode(cfg_.ledPin, OUTPUT);
  setLed(false);

  const uint64_t mac = ESP.getEfuseMac();
  char name[32];
  snprintf(name, sizeof(name), "PresenceSensor-%02X%02X",
           static_cast<uint8_t>(mac >> 32), static_cast<uint8_t>(mac >> 40));
  hotspotName_ = name;

  prefs_.begin(kPrefsNs, false);
  ssid_ = prefs_.getString(kKeySsid, "");
  pass_ = prefs_.getString(kKeyPass, "");
  const bool pairingRequested = prefs_.getBool(kKeyPairing, false);
  if (pairingRequested) prefs_.remove(kKeyPairing);

  WiFi.persistent(false);  // our Preferences are the one source of truth

  if (ssid_.isEmpty()) {
    Serial.println("Wi-Fi: no network saved yet.");
    startPairing();
  } else if (pairingRequested) {
    startPairing();
  } else {
    Serial.printf("Wi-Fi: saved network is \"%s\".\n", ssid_.c_str());
    WiFi.mode(WIFI_STA);
    WiFi.enableIPv6(true);  // Matter runs over IPv6
    failures_ = 0;
    state_ = State::Connecting;
    startAttempt(millis());
  }
}

void WifiSetup::loop() {
  const uint32_t now = millis();
  if (restartAtMs_ != 0 && static_cast<int32_t>(now - restartAtMs_) >= 0) {
    Serial.println("Wi-Fi: restarting now.");
    Serial.flush();
    ESP.restart();
  }

  switch (state_) {
    case State::Connecting:
      tickConnecting(now);
      break;
    case State::Connected:
      if (WiFi.status() != WL_CONNECTED) {
        Serial.println("Wi-Fi: connection lost, reconnecting...");
        failures_ = 0;
        state_ = State::Connecting;
        setLed(true);
        attemptStartMs_ = now;  // the Wi-Fi driver is already retrying; count from now
      }
      break;
    case State::Pairing:
      tickPairing(now);
      break;
    case State::Offline:
      break;
  }
}

// ---------------------------------------------------------------- connecting

void WifiSetup::startAttempt(uint32_t now) {
  Serial.printf("Wi-Fi: attempt %u/%u to join \"%s\"...\n", failures_ + 1,
                cfg_.maxFailedAttempts, ssid_.c_str());
  setLed(true);  // solid on while waiting to connect
  if (networkInUse_) {
    WiFi.reconnect();  // Matter is running: don't tear the interface down
  } else {
    WiFi.disconnect();
    WiFi.begin(ssid_.c_str(), pass_.c_str());
  }
  attemptStartMs_ = now;
}

void WifiSetup::tickConnecting(uint32_t now) {
  if (WiFi.status() == WL_CONNECTED) {
    failures_ = 0;
    state_ = State::Connected;
    setLed(false);
    Serial.printf("Wi-Fi: connected to \"%s\", IP %s, signal %d dBm.\n", WiFi.SSID().c_str(),
                  WiFi.localIP().toString().c_str(), WiFi.RSSI());
    return;
  }
  if (now - attemptStartMs_ < cfg_.attemptTimeoutMs) return;

  ++failures_;
  Serial.printf("Wi-Fi: attempt %u/%u failed (%s).\n", failures_, cfg_.maxFailedAttempts,
                wlStatusName(WiFi.status()));
  if (failures_ >= cfg_.maxFailedAttempts) {
    Serial.printf("Wi-Fi: %u attempts in a row failed.\n", failures_);
    requestPairing();
    return;
  }
  startAttempt(now);
}

// ---------------------------------------------------------------- pairing mode

void WifiSetup::requestPairing() {
  if (state_ == State::Pairing) return;
  if (networkInUse_) {
    // Matter owns the Wi-Fi stack now; switch modes through a clean reboot.
    Serial.println("Wi-Fi: rebooting into pairing mode...");
    prefs_.putBool(kKeyPairing, true);
    state_ = State::Offline;
    restartAtMs_ = millis() + 300;
    return;
  }
  startPairing();
}

void WifiSetup::forget() {
  prefs_.remove(kKeySsid);
  prefs_.remove(kKeyPass);
  ssid_ = "";
  pass_ = "";
}

void WifiSetup::scan() {
  Serial.println("Wi-Fi: scanning for networks...");
  const int n = WiFi.scanNetworks(/*async=*/false, /*show_hidden=*/false);
  networks_.clear();
  for (int i = 0; i < n; ++i) {
    const String ssid = WiFi.SSID(i);
    if (ssid.isEmpty()) continue;
    const int32_t rssi = WiFi.RSSI(i);
    const bool secure = WiFi.encryptionType(i) != WIFI_AUTH_OPEN;
    // The same network name can come from several access points: keep the strongest.
    auto it = std::find_if(networks_.begin(), networks_.end(),
                           [&](const Network& x) { return x.ssid == ssid; });
    if (it == networks_.end()) networks_.push_back({ssid, rssi, secure});
    else if (rssi > it->rssi) *it = {ssid, rssi, secure};
  }
  WiFi.scanDelete();
  std::sort(networks_.begin(), networks_.end(),
            [](const Network& a, const Network& b) { return a.rssi > b.rssi; });
  Serial.printf("Wi-Fi: found %u networks.\n", static_cast<unsigned>(networks_.size()));
}

void WifiSetup::startPairing() {
  WiFi.disconnect();
  WiFi.mode(WIFI_AP_STA);  // AP for the phone, STA so we can scan
  scan();

  const bool open = cfg_.hotspotPassword == nullptr || cfg_.hotspotPassword[0] == '\0';
  WiFi.softAP(hotspotName_.c_str(), open ? nullptr : cfg_.hotspotPassword);
  delay(100);
  const IPAddress ip = WiFi.softAPIP();

  // Captive portal: answer every DNS lookup with our own IP so the phone's
  // "sign in to network" check lands on our page.
  dns_.setErrorReplyCode(DNSReplyCode::NoError);
  dns_.start(53, "*", ip);

  addRoutes();
  server_.begin();

  state_ = State::Pairing;
  pairingIdleSinceMs_ = millis();
  lastStations_ = 0;

  Serial.println();
  Serial.println("================ WI-FI PAIRING MODE ================");
  Serial.printf ("1. On your phone, join Wi-Fi \"%s\"%s\n", hotspotName_.c_str(),
                 open ? " (no password)" : "");
  Serial.printf ("2. A setup page should open. If not, browse to http://%s\n",
                 ip.toString().c_str());
  Serial.println("3. Pick your network, enter the password, tap Save.");
  Serial.printf ("Pairing mode ends after %lu min if no phone connects.\n",
                 static_cast<unsigned long>(cfg_.pairingIdleTimeoutMs / 60000));
  Serial.println("====================================================");
}

void WifiSetup::stopPairing() {
  server_.stop();
  dns_.stop();
  WiFi.softAPdisconnect(true);
}

void WifiSetup::tickPairing(uint32_t now) {
  dns_.processNextRequest();
  server_.handleClient();

  setLed(((now / kBlinkHalfMs) % 2) == 0);  // blink 2x per second

  const int stations = WiFi.softAPgetStationNum();
  if (stations != lastStations_) {
    Serial.printf("Wi-Fi: %d device(s) connected to the pairing hotspot.\n", stations);
    lastStations_ = stations;
  }
  if (stations > 0) {
    pairingIdleSinceMs_ = now;  // someone is here: don't time out
    return;
  }
  if (restartAtMs_ != 0) return;  // already saved; about to restart
  if (now - pairingIdleSinceMs_ < cfg_.pairingIdleTimeoutMs) return;

  Serial.println("Wi-Fi: pairing mode timed out (no phone connected).");
  stopPairing();
  if (!ssid_.isEmpty()) {
    Serial.println("Wi-Fi: trying the saved network again.");
    WiFi.mode(WIFI_STA);
    WiFi.enableIPv6(true);
    failures_ = 0;
    state_ = State::Connecting;
    startAttempt(now);
  } else {
    WiFi.mode(WIFI_OFF);
    state_ = State::Offline;
    setLed(false);
    Serial.println("Wi-Fi: no network saved, staying offline. Hold BOOT 3 s for pairing mode.");
  }
}

// ---------------------------------------------------------------- web server

void WifiSetup::addRoutes() {
  if (routesAdded_) return;
  routesAdded_ = true;
  server_.on("/", HTTP_GET, [this] { handleRoot(); });
  server_.on("/networks", HTTP_GET, [this] {
    String json = "[";
    for (size_t i = 0; i < networks_.size(); ++i) {
      const Network& n = networks_[i];
      if (i) json += ',';
      json += "{\"ssid\":\"" + jsonEscape(n.ssid) + "\",\"rssi\":" + String(n.rssi) +
              ",\"secure\":" + (n.secure ? "true" : "false") + "}";
    }
    json += "]";
    server_.send(200, "application/json", json);
  });
  server_.on("/rescan", HTTP_POST, [this] { handleRescan(); });
  server_.on("/save", HTTP_POST, [this] { handleSave(); });
  server_.onNotFound([this] { handleRedirect(); });
}

void WifiSetup::handleRoot() {
  server_.sendHeader("Cache-Control", "no-store");
  server_.send(200, "text/html", kSetupPageHtml);
}

void WifiSetup::handleRescan() {
  scan();
  server_.sendHeader("Location", "/networks");
  server_.send(303);
}

void WifiSetup::handleSave() {
  const String ssid = server_.arg("ssid");
  const String pass = server_.arg("pass");
  if (ssid.isEmpty() || ssid.length() > 32) {
    server_.send(400, "text/plain", "Please choose a network (1-32 characters).");
    return;
  }
  if (pass.length() > 63 || (pass.length() > 0 && pass.length() < 8)) {
    server_.send(400, "text/plain", "Wi-Fi passwords are 8-63 characters (or empty for open networks).");
    return;
  }
  prefs_.putString(kKeySsid, ssid);
  prefs_.putString(kKeyPass, pass);
  ssid_ = ssid;
  pass_ = pass;
  Serial.printf("Wi-Fi: saved network \"%s\". Restarting to connect.\n", ssid.c_str());
  server_.send(200, "text/plain",
               "Saved! The sensor is restarting and will join \"" + ssid +
               "\". Reconnect your phone to your normal Wi-Fi.");
  restartAtMs_ = millis() + 1500;  // let the response reach the phone first
}

// Anything else (phone connectivity checks, typos): send to the setup page.
void WifiSetup::handleRedirect() {
  server_.sendHeader("Location", "http://" + WiFi.softAPIP().toString() + "/");
  server_.send(302);
}
