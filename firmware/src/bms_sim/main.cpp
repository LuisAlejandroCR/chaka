// main.cpp: the chaka BMS simulator (bare ESP32-S3). A pretend 13S lithium pack that talks on the CAN bus:
//   0x110 status every 100 ms, 0x111 limits every 500 ms, 0x112 ack for every 0x210 charge request.
// It charges only while a charger keeps asking (a request at least every 1.5 s) and it accepted the last one:
// the BMS side is fail-closed too. The BOOT button silences it completely (no status, no ack) to show
// what the QNX guard does when the BMS stops talking; the fault button (GPIO7) toggles an over-temperature fault
// to show QNX blocking a BMS that talks but is unsafe. Not a real BMS model; numbers are for the demo.
#include <Arduino.h>

#include "can_bus.h"
#include "demo_frames.h"
#include "pins.h"

namespace {

constexpr char kFirmware[] = "chaka-bms-sim/0.2.1";
constexpr uint32_t kRequestWindowMs = 1500;
constexpr int kCells = 13;

bool muted = false;
uint8_t faults = 0;
float soc = 42.0f;    // %
float temp_c = 27.0f;
uint8_t counter = 0;
bool charging = false;
chaka::Freshness request_seen(kRequestWindowMs);
uint32_t last_status = 0, last_limits = 0, last_sim = 0, last_log = 0;
uint32_t tx_ok = 0, tx_fail = 0;

uint16_t pack_dv() {
  const float cell = 3.30f + 0.90f * (soc / 100.0f);  // 3.30 V empty .. 4.20 V full, linear for the demo
  return static_cast<uint16_t>(cell * kCells * 10.0f + 0.5f);
}

chaka::BmsState state() {
  if (faults) return chaka::BmsState::Fault;
  return charging ? chaka::BmsState::Charging : chaka::BmsState::Ready;
}

// The board RGB LED: blue ready, green charging, red fault, blinking white silent. Its GPIO depends on the
// DevKitC-1 revision (48 on v1.0, 38 on v1.1); "led <pin>" tries another one without reflashing.
int led_pin = pins::BMS_RGB_LED;

void led() {
  const uint32_t t = millis();
  const uint8_t w = (t / 250) % 2 ? 20 : 0;
  if (muted) neopixelWrite(led_pin, w, w, w);
  else if (faults) neopixelWrite(led_pin, 40, 0, 0);
  else if (charging) neopixelWrite(led_pin, 0, 40, 0);
  else neopixelWrite(led_pin, 0, 0, 40);
}

void send(const chaka::CanFrame& f) {
  if (muted) return;
  if (canbus::send(f, 5)) ++tx_ok;
  else ++tx_fail;
}

void on_request(const chaka::ChargeRequest& r, uint32_t now) {
  chaka::BmsAck ack;
  ack.counter = r.counter;
  ack.faults = faults;
  const bool can_charge = faults == 0 && soc < 100.0f;
  if (r.cmd == chaka::ChargeCmd::Start && can_charge) {
    ack.result = chaka::AckResult::Accept;
    request_seen.seen(now);
  } else {
    ack.result = r.cmd == chaka::ChargeCmd::Stop ? chaka::AckResult::Accept : chaka::AckResult::Reject;
    request_seen.reset();
  }
  if (!muted) send(chaka::pack(ack));
}

void poll_can(uint32_t now) {
  chaka::CanFrame f;
  for (int i = 0; i < 16 && canbus::receive(f, 0); ++i) {
    chaka::ChargeRequest r;
    if (chaka::unpack(f, r)) on_request(r, now);
  }
}

void simulate(uint32_t now) {
  const float dt = (now - last_sim) / 1000.0f;
  last_sim = now;
  charging = !muted && faults == 0 && request_seen.alive(now) && soc < 100.0f;
  if (charging) {
    soc += dt / 3.0f;  // 1 % every 3 s: demo speed, not physics
    if (soc > 100.0f) soc = 100.0f;
    temp_c += (36.0f - temp_c) * dt / 60.0f;
  } else {
    temp_c += (27.0f - temp_c) * dt / 90.0f;
  }
}

void send_periodic(uint32_t now) {
  if (now - last_status >= 100) {
    last_status = now;
    chaka::BmsStatus s;
    s.state = state();
    s.soc_pct = static_cast<uint8_t>(soc);
    s.pack_dv = pack_dv();
    s.current_da = charging ? 50 : 0;  // 5.0 A while charging
    s.max_temp_c = static_cast<int16_t>(temp_c + 0.5f);
    s.counter = counter++;
    send(chaka::pack(s));
  }
  if (now - last_limits >= 500) {
    last_limits = now;
    chaka::BmsLimits l;
    l.max_charge_dv = static_cast<uint16_t>(4.20f * kCells * 10.0f);
    l.max_charge_da = 100;  // 10 A
    l.faults = faults;
    send(chaka::pack(l));
  }
}

void set_muted(bool m) {
  muted = m;
  Serial.printf("bms %s\n", muted ? "SILENT (no frames at all)" : "talking");
}

void handle_serial() {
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
    if (strcmp(line, "mute") == 0) set_muted(true);
    else if (strcmp(line, "talk") == 0) set_muted(false);
    else if (strcmp(line, "fault ot") == 0) faults |= chaka::kFaultOverTemp;
    else if (strcmp(line, "fault ov") == 0) faults |= chaka::kFaultOverVoltage;
    else if (strcmp(line, "fault cell") == 0) faults |= chaka::kFaultCellImbalance;
    else if (strcmp(line, "clear") == 0) faults = 0;
    else if (sscanf(line, "soc %d", &v) == 1) soc = constrain(v, 0, 100);
    else if (sscanf(line, "led %d", &v) == 1 && v >= 0 && v <= 48) {
      neopixelWrite(led_pin, 0, 0, 0);
      led_pin = v;
      Serial.printf("led on GPIO %d\n", led_pin);
    }
    else Serial.println("commands: mute | talk | fault ot|ov|cell | clear | soc <0-100> | led <gpio>");
    Serial.printf("bms state %s soc %d faults 0x%02X %s\n", chaka::bms_state_name(state()), (int)soc, faults,
                  muted ? "SILENT" : "talking");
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

Button mute_button{pins::BMS_BUTTON};
Button fault_button{pins::BMS_FAULT_BUTTON};

void handle_buttons(uint32_t now) {
  if (mute_button.pressed(now)) set_muted(!muted);
  if (fault_button.pressed(now)) {
    faults ^= chaka::kFaultOverTemp;
    Serial.printf("button: fault over-temp %s\n", (faults & chaka::kFaultOverTemp) ? "ON" : "cleared");
  }
}

}  // namespace

void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.printf("{\"t\":\"hello\",\"fw\":\"%s\"}\n", kFirmware);
  pinMode(pins::BMS_BUTTON, INPUT_PULLUP);
  pinMode(pins::BMS_FAULT_BUTTON, INPUT_PULLUP);
  canbus::begin(canbus::kMode, pins::CAN_TX, pins::CAN_RX, pins::CAN_BITRATE);
  last_sim = millis();
}

void loop() {
  const uint32_t now = millis();
  canbus::service();
  poll_can(now);
  simulate(now);
  send_periodic(now);
  handle_serial();
  handle_buttons(now);
  led();
  if (now - last_log >= 1000) {
    last_log = now;
    const canbus::Health h = canbus::health();
    Serial.printf("stat %s soc %d %u.%uV %s tx %lu fail %lu bus %u tec %u rec %u\n", chaka::bms_state_name(state()),
                  (int)soc, pack_dv() / 10, pack_dv() % 10, muted ? "SILENT" : "talking", (unsigned long)tx_ok,
                  (unsigned long)tx_fail, (unsigned)h.state, h.tx_err, h.rx_err);
  }
  delay(1);
}
