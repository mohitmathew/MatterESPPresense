// WifiSetup.h: joins your Wi-Fi, or runs a "Wi-Fi pairing mode" web page to pick one.
//
// Boot:
//   no network saved           -> pairing mode
//   network saved              -> try to connect (LED solid on while trying)
//   4 failed attempts in a row -> pairing mode
//
// Pairing mode:
//   - the board becomes its own Wi-Fi hotspot "PresenceSensor-XXXX"
//   - join it from your phone; a setup page opens (or browse to http://192.168.4.1)
//   - the page lists nearby networks, strongest first; pick one and enter the password
//   - the choice is saved in flash and the board reboots to join it
//   - LED blinks twice a second
//   - if no phone joins the hotspot for 10 minutes, pairing mode ends:
//       a saved network exists -> try it again (4 more attempts)
//       nothing saved          -> stay offline (radar still runs; hold BOOT 3 s to retry)
//
// Everything is non-blocking: call loop() often so the radar keeps being read.

#pragma once
#include <Arduino.h>
#include <DNSServer.h>
#include <Preferences.h>
#include <WebServer.h>
#include <WiFi.h>
#include <vector>

class WifiSetup {
 public:
  enum class State { Connecting, Connected, Pairing, Offline };

  struct Config {
    int      ledPin;
    bool     ledActiveLow        = true;
    uint8_t  maxFailedAttempts   = 4;
    uint32_t attemptTimeoutMs    = 20000;           // per connection attempt
    uint32_t pairingIdleTimeoutMs = 10UL * 60 * 1000;  // no phone connected this long => give up
    const char* hotspotPassword  = "";              // "" = open hotspot, else >= 8 chars
  };

  void begin(const Config& cfg);
  void loop();

  State state() const { return state_; }
  const char* stateName() const;
  bool isConnected() const { return state_ == State::Connected; }

  // Call once something (Matter) is running on top of the Wi-Fi connection.
  // From then on, entering pairing mode is done with a clean reboot.
  void setNetworkInUse() { networkInUse_ = true; }

  // Enter Wi-Fi pairing mode (the saved network is kept until a new one is saved).
  void requestPairing();
  // Erase the saved network.
  void forget();

 private:
  struct Network { String ssid; int32_t rssi; bool secure; };

  void startAttempt(uint32_t now);
  void tickConnecting(uint32_t now);
  void startPairing();
  void stopPairing();
  void tickPairing(uint32_t now);
  void scan();
  void setLed(bool on);
  void addRoutes();
  void handleRoot();
  void handleSave();
  void handleRescan();
  void handleRedirect();

  Config      cfg_{};
  State       state_ = State::Offline;
  Preferences prefs_;
  String      ssid_, pass_;
  String      hotspotName_;
  WebServer   server_{80};
  DNSServer   dns_;
  std::vector<Network> networks_;
  bool        routesAdded_   = false;
  bool        networkInUse_  = false;
  uint8_t     failures_      = 0;
  uint32_t    attemptStartMs_ = 0;
  uint32_t    pairingIdleSinceMs_ = 0;
  int         lastStations_  = 0;
  uint32_t    restartAtMs_   = 0;
};
