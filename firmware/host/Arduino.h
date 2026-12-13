// Arduino.h: the few Arduino calls the two boards use, for the host build of their real main.cpp (see host_board.cpp).
// Only what src/gateway/main.cpp and src/test_bench/main.cpp need: a new call there has to be added here.
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>

constexpr int LOW = 0, HIGH = 1, INPUT_PULLUP = 5;

uint32_t millis();
uint32_t micros();
void delay(uint32_t ms);
inline void pinMode(int, int) {}
inline int digitalRead(int) { return HIGH; }  // no button is ever down: the rehearsal types "driver" and "car off"
inline uint32_t analogReadMilliVolts(int) { return 3300; }  // every knob at its end
inline void neopixelWrite(int, uint8_t, uint8_t, uint8_t) {}

struct HostSerial {  // stdin and stdout
  void begin(unsigned long) {}
  void setTxBufferSize(size_t) {}
  int available();
  int read();
  void println(const char* s = "") { puts(s); }
  template <typename... A>
  void printf(const char* format, A... args) { ::printf(format, args...); }
  void printf(const char* s) { fputs(s, stdout); }
};
extern HostSerial Serial;

struct HostEsp {
  uint32_t getFreeHeap() const { return 0; }
};
extern HostEsp ESP;
