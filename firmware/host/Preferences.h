// Preferences.h: the memory of a board as one small file per key in $CHAKA_NVS, so the host build also remembers its
// settings after a reset.
#pragma once

#include <stdint.h>

class Preferences {
 public:
  bool begin(const char*, bool) { return true; }
  bool getBool(const char* key, bool missing) { return get(key, missing) != 0; }
  void putBool(const char* key, bool v) { put(key, v); }
  uint8_t getUChar(const char* key, uint8_t missing) { return static_cast<uint8_t>(get(key, missing)); }
  void putUChar(const char* key, uint8_t v) { put(key, v); }

 private:
  int get(const char* key, int missing);
  void put(const char* key, int v);
};
