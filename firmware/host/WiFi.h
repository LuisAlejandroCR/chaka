// WiFi.h: a network that is always up, for the host build of the gateway. Its address is the one QNX in QEMU uses to
// reach the computer, so the "ip" command answers something the bridge can use, as on the real box.
#pragma once

#include <stdint.h>

#include <string>

constexpr int WL_CONNECTED = 3, WIFI_STA = 1;

struct IPAddress {
  uint32_t value = 0;  // network byte order
  std::string toString() const;
  bool operator!=(const IPAddress& o) const { return value != o.value; }
};

struct HostWiFi {
  int status() const { return WL_CONNECTED; }
  void mode(int) {}
  void setSleep(bool) {}
  void begin(const char*, const char*) {}
  void disconnect() {}
  IPAddress localIP() const;
};
extern HostWiFi WiFi;
