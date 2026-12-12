// main.cpp: the test bench of the takeover demo (bare ESP32-S3): a simulated car that talks on the CAN bus.
//   0x120 car status every 100 ms: laser and ultrasonic distance, and what the driver asks for.
//   0x121 autopilot status every 100 ms: how sure the simulated autopilot is. There is no real autopilot.
// Distances come from the real sensors or, for tests without them, from knobs ("source knobs|sensors", remembered).
// The GPIO7 button is the driver taking the control or giving it back; BOOT silences the whole car.
// It decides nothing: who drives is decided by qnx/takeover_guard, and the board LED repeats that answer.
#include <Arduino.h>
#include <Preferences.h>

#include "can_bus.h"
#include "car_inputs.h"
#include "demo_frames.h"
#include "pins.h"
#include "sensors.h"
#include "takeover_frames.h"

namespace {

constexpr char kFirmware[] = "chaka-test-bench/0.1.0";
constexpr uint32_t kFrameMs = 100;
constexpr uint32_t kDecisionWindowMs = 1000;  // decision every 200 ms

Preferences settings;
bool from_sensors = false;
bool muted = false;             // the whole car
bool pilot_silent = false;
bool laser_off = false, ultrasonic_off = false;  // pretend a sensor is missing, from either source
uint8_t confidence = 90;        // of the simulated autopilot when the knobs are not in use
chaka::CarStatus car;
chaka::PilotStatus pilot;
chaka::TakeoverDecision decision;
chaka::Freshness decision_seen(kDecisionWindowMs);
uint32_t last_frame = 0, last_log = 0;
uint32_t tx_ok = 0, tx_fail = 0;

void send(const chaka::CanFrame& f) {
  if (muted) return;
  if (canbus::send(f, 5)) ++tx_ok;
  else ++tx_fail;
}

uint32_t knob_mv(int pin) {
  uint32_t sum = 0;
  for (int i = 0; i < 8; ++i) sum += analogReadMilliVolts(pin);
  return sum / 8;
}

void send_car(uint32_t now) {
  chaka::Distance laser, ultrasonic;
  if (from_sensors) {
    laser = sensors::laser(now);
    ultrasonic = sensors::ultrasonic(now);
  } else {
    laser = {chaka::knob_distance_mm(knob_mv(pins::BENCH_KNOB_LASER)), true};
    ultrasonic = {chaka::knob_distance_mm(knob_mv(pins::BENCH_KNOB_ULTRASONIC)), true};
  }
  if (laser_off) laser = {};
  if (ultrasonic_off) ultrasonic = {};
  car.laser_mm = laser.mm;
  car.ultrasonic_mm = ultrasonic.mm;
  car.flags = (laser.valid ? chaka::kLaserValid : 0) | (ultrasonic.valid ? chaka::kUltrasonicValid : 0) |
              (from_sensors ? chaka::kFromSensors : 0);
  ++car.counter;
  send(chaka::pack(car));
}

void send_pilot() {
  pilot.confidence_pct = from_sensors ? confidence : chaka::knob_confidence_pct(knob_mv(pins::BENCH_KNOB_CONFIDENCE));
  ++pilot.counter;
  if (!pilot_silent) send(chaka::pack(pilot));
}

void press_driver_button(uint32_t now) {
  const bool driver_has_it =
      decision_seen.alive(now) && decision.reason == chaka::TakeoverReason::DriverTook;
  car.driver = chaka::next_request(car.driver, driver_has_it);
  send_car(now);  // at once: a driver does not wait for the next period
  Serial.printf("driver: %s\n", car.driver == chaka::DriverRequest::Take ? "takes the control" : "gives it back");
}

void poll_can(uint32_t now) {
  chaka::CanFrame f;
  for (int i = 0; i < 16 && canbus::receive(f, 0); ++i)
    if (chaka::unpack(f, decision)) decision_seen.seen(now);
}

// The board LED says who drives: green AUTO, red STOP, blue DRIVER, amber no fresh decision, blinking white muted.
void led(uint32_t now) {
  uint8_t r = 30, g = 18, b = 0;
  if (muted) r = g = b = (now / 250) % 2 ? 20 : 0;
  else if (decision_seen.alive(now)) {
    r = decision.decision == chaka::Takeover::Stop ? 40 : 0;
    g = decision.decision == chaka::Takeover::Auto ? 40 : 0;
    b = decision.decision == chaka::Takeover::Driver ? 40 : 0;
  }
  neopixelWrite(pins::BENCH_RGB_LED, r, g, b);
}

void set_muted(bool m) {
  muted = m;
  Serial.printf("car %s\n", muted ? "SILENT (no frames at all)" : "talking");
}

void set_source(bool use_sensors) {
  from_sensors = use_sensors;
  settings.putBool("sensors", use_sensors);
}

void handle_serial(uint32_t now) {
  static char line[32];
  static size_t len = 0;
  while (Serial.available() > 0) {
    const int c = Serial.read();
    if (c != '\n' && c != '\r') {
      if (len < sizeof(line) - 1) line[len++] = static_cast<char>(c);
      continue;
    }
    if (len == 0) continue;
    line[len] = 0;
    len = 0;
    int v = 0;
    if (strcmp(line, "source sensors") == 0) set_source(true);
    else if (strcmp(line, "source knobs") == 0) set_source(false);
    else if (strcmp(line, "laser off") == 0) laser_off = true;
    else if (strcmp(line, "laser on") == 0) laser_off = false;
    else if (strcmp(line, "ultra off") == 0) ultrasonic_off = true;
    else if (strcmp(line, "ultra on") == 0) ultrasonic_off = false;
    else if (strcmp(line, "pilot off") == 0) pilot_silent = true;
    else if (strcmp(line, "pilot on") == 0) pilot_silent = false;
    else if (strcmp(line, "car off") == 0) set_muted(true);
    else if (strcmp(line, "car on") == 0) set_muted(false);
    else if (strcmp(line, "driver") == 0) press_driver_button(now);
    else if (sscanf(line, "conf %d", &v) == 1 && v >= 0 && v <= 100) confidence = static_cast<uint8_t>(v);
    else {
      Serial.println("commands: source knobs|sensors | laser on|off | ultra on|off | pilot on|off | car on|off | "
                     "driver | conf <0-100> (with sensors; the knobs have their own)");
      continue;
    }
    Serial.printf("ok %s\n", line);
  }
}

// A debounced push button to GND: true once per press. 40 ms debounce.
struct Button {
  int pin;
  bool was_down = false;
  uint32_t changed = 0;
  bool pressed(uint32_t now) {
    const bool down = digitalRead(pin) == LOW;
    if (down == was_down || now - changed <= 40) return false;
    changed = now;
    was_down = down;
    return down;
  }
};

Button driver_button{pins::BENCH_DRIVER_BUTTON};
Button mute_button{pins::BENCH_MUTE_BUTTON};

void print_distance(const char* name, uint16_t mm, uint8_t valid) {
  if (valid) Serial.printf(" %s %u", name, mm);
  else Serial.printf(" %s missing", name);
}

}  // namespace

void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.printf("{\"t\":\"hello\",\"fw\":\"%s\"}\n", kFirmware);
  pinMode(pins::BENCH_DRIVER_BUTTON, INPUT_PULLUP);
  pinMode(pins::BENCH_MUTE_BUTTON, INPUT_PULLUP);
  settings.begin("chaka", false);
  from_sensors = settings.getBool("sensors", false);
  if (!sensors::begin()) Serial.println("sensors: task FAILED");
  canbus::begin(canbus::kMode, pins::CAN_TX, pins::CAN_RX, pins::CAN_BITRATE);
}

void loop() {
  const uint32_t now = millis();
  canbus::service();
  poll_can(now);
  handle_serial(now);
  if (driver_button.pressed(now)) press_driver_button(now);
  if (mute_button.pressed(now)) set_muted(!muted);
  if (now - last_frame >= kFrameMs) {
    last_frame = now;
    send_car(now);
    send_pilot();
    led(now);
  }
  if (now - last_log >= 1000) {
    last_log = now;
    const canbus::Health h = canbus::health();
    const bool fresh = decision_seen.alive(now);
    Serial.printf("stat %s", from_sensors ? "sensors" : "knobs");
    print_distance("laser", car.laser_mm, car.flags & chaka::kLaserValid);
    print_distance("ultra", car.ultrasonic_mm, car.flags & chaka::kUltrasonicValid);
    Serial.printf(" conf %u driver %u qnx %s (%s) tx %lu fail %lu bus %u tec %u rec %u%s%s\n", pilot.confidence_pct,
                  (unsigned)car.driver, fresh ? chaka::takeover_name(decision.decision) : "UNSURE",
                  fresh ? chaka::takeover_reason_name(decision.reason) : "no fresh decision", (unsigned long)tx_ok,
                  (unsigned long)tx_fail, (unsigned)h.state, h.tx_err, h.rx_err, muted ? " SILENT" : "",
                  pilot_silent ? " pilot silent" : "");
  }
  delay(1);
}
