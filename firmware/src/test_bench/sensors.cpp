// sensors.cpp: reads the laser (VL53L0X over I2C, continuous mode) and the ultrasonic sensor (US-100 in
// trigger/echo mode) one after the other, forever, in a low-priority task (see sensors.h).
// What a raw reading means is decided in lib/chaka_core/car_inputs.cpp, which is tested on the host.
#include "sensors.h"

#include <Arduino.h>
#include <VL53L0X.h>
#include <Wire.h>

#include "pins.h"

namespace sensors {
namespace {

constexpr uint32_t kMaxAgeMs = 300;
constexpr uint32_t kRetryMs = 1000;        // an absent laser is looked for again once per second
constexpr uint32_t kEchoStartUs = 10000;   // the echo line must rise this soon after the trigger
constexpr uint32_t kEchoMaxUs = 12000;     // about 2 m there and back

struct Latest {
  chaka::Distance distance;
  uint32_t at_ms = 0;
};
Latest latest_laser, latest_ultrasonic;
portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;

VL53L0X vl53;
bool laser_ready = false;
uint32_t laser_try_ms = 0;

void store(Latest& where, chaka::Distance d) {
  portENTER_CRITICAL(&lock);
  where.distance = d;
  where.at_ms = millis();
  portEXIT_CRITICAL(&lock);
}

chaka::Distance load(const Latest& from, uint32_t now_ms) {
  portENTER_CRITICAL(&lock);
  const Latest l = from;
  portEXIT_CRITICAL(&lock);
  // Signed: the task may have stored a reading a moment after now_ms was taken.
  const int32_t age = static_cast<int32_t>(now_ms - l.at_ms);
  return age < static_cast<int32_t>(kMaxAgeMs) ? l.distance : chaka::Distance{};
}

void read_laser() {
  if (!laser_ready) {
    if (laser_try_ms != 0 && millis() - laser_try_ms < kRetryMs) return;
    laser_try_ms = millis();
    vl53.setTimeout(100);
    if (!vl53.init()) return;
    vl53.startContinuous();
    laser_ready = true;
    Serial.println("laser: VL53L0X ready");
  }
  const uint16_t mm = vl53.readRangeContinuousMillimeters();
  if (vl53.timeoutOccurred() || vl53.last_status != 0) {
    laser_ready = false;
    store(latest_laser, chaka::Distance{});
    Serial.println("laser: lost");
    return;
  }
  store(latest_laser, chaka::laser_distance(mm));
}

// Waits until the echo line has the given level. False if it did not happen in time.
bool echo_is(int level, uint32_t timeout_us) {
  const uint32_t start = micros();
  while (digitalRead(pins::BENCH_ULTRASONIC_ECHO) != level)
    if (micros() - start > timeout_us) return false;
  return true;
}

void read_ultrasonic() {
  // Still high: the last pulse had no echo and is running out. Nothing new to say; if it stays, the reading ages.
  if (digitalRead(pins::BENCH_ULTRASONIC_ECHO) == HIGH) return;
  digitalWrite(pins::BENCH_ULTRASONIC_TRIG, HIGH);
  delayMicroseconds(10);
  digitalWrite(pins::BENCH_ULTRASONIC_TRIG, LOW);
  const bool started = echo_is(HIGH, kEchoStartUs);
  const uint32_t rose = micros();
  const bool ended = started && echo_is(LOW, kEchoMaxUs);
  store(latest_ultrasonic, chaka::ultrasonic_distance(started, ended, micros() - rose));
}

void task(void*) {
  for (;;) {
    read_laser();
    read_ultrasonic();
    vTaskDelay(pdMS_TO_TICKS(50));  // also lets the last ultrasonic burst die out
  }
}

}  // namespace

bool begin() {
  pinMode(pins::BENCH_ULTRASONIC_TRIG, OUTPUT);
  digitalWrite(pins::BENCH_ULTRASONIC_TRIG, LOW);
  pinMode(pins::BENCH_ULTRASONIC_ECHO, INPUT_PULLDOWN);  // unplugged reads low: missing, not far
  Wire.begin(pins::BENCH_LASER_SDA, pins::BENCH_LASER_SCL, 400000);
  return xTaskCreatePinnedToCore(task, "sensors", 4096, nullptr, 1, nullptr, 0) == pdPASS;
}

chaka::Distance laser(uint32_t now_ms) { return load(latest_laser, now_ms); }
chaka::Distance ultrasonic(uint32_t now_ms) { return load(latest_ultrasonic, now_ms); }

}  // namespace sensors
