// remote.h: the car's own Wi-Fi network, chaka-remote, with the page to drive it by hand. No router, no internet, no QNX.
// It runs in tasks of its own on the other core: nothing here ever waits inside loop(), which is what stops the wheels.
// What the texts mean is in remote_link.h. On the computer, firmware/host/host_board.cpp takes its place.
#pragma once

#include <stdint.h>

#include "remote_link.h"

namespace remote {

struct Message {
  int who = 0;          // the same number for as long as that phone stays connected
  bool closed = false;  // it left, and there is no text
  uint32_t at_ms = 0;   // when it arrived
  char text[chaka::kPhoneTextMax + 1] = "";
};

bool begin();          // false if there is no network: the car works as always, without a phone
void print_address();  // the network, its password and the address to open, on the serial port
bool receive(Message& out);                  // false if nothing arrived
void publish(const char* view, int driver);  // what every phone shows, and which one drives
int phones();                                // how many are connected

}  // namespace remote
