// WiFiUdp.h: the UDP port of the gateway as a loopback socket, for the host build.
#pragma once

#include <stddef.h>

#include "WiFi.h"

class WiFiUDP {
 public:
  int begin(uint16_t port);
  void stop();
  int parsePacket();
  int read(uint8_t* out, size_t size);
  IPAddress remoteIP() const { return from_; }
  uint16_t remotePort() const { return from_port_; }
  void beginPacket(const IPAddress& to, uint16_t port) { to_ = to, to_port_ = port, out_len_ = 0; }
  size_t write(const uint8_t* data, size_t len);
  int endPacket();

 private:
  int fd_ = -1;
  uint8_t in_[256], out_[256];
  size_t in_len_ = 0, out_len_ = 0;
  IPAddress from_, to_;
  uint16_t from_port_ = 0, to_port_ = 0;
};
