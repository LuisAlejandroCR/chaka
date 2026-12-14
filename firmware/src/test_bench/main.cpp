// main.cpp: the test bench of the takeover demo (bare ESP32-S3): a simulated car that talks on the CAN bus.
//   0x120 car status every 100 ms: laser and ultrasonic distance, and what the driver asks for.
//   0x121 autopilot status every 100 ms: how sure the simulated autopilot is. There is no real autopilot.
// Distances come from the real sensors or, for tests without them, from knobs ("source knobs|sensors", remembered) or
// from the serial port ("source sim", forgotten at every reset; tools/host/rehearse.py types them).
// The GPIO7 button is the driver taking the control or giving it back; BOOT silences the whole car. At
// the start, and once a fault ended in DRIVER, it stays DRIVER until that button gives the control back: one press
// (DriverRequests in car_inputs.h).
// The motors turn only with a fresh AUTO or TAKEOVER from QNX, once the driver handed the car over, and slow down gently
// when that ends (lib/chaka_core/motor_rule.h). If the decisions stop arriving, the car asks for DRIVER itself: QNX may
// still hear it and know nothing.
// Or a person drives it from a phone, over the Wi-Fi of the car itself and also with no QNX (lib/chaka_core/manual_drive.h).
// Who drives is decided by qnx/takeover_guard, and the board LED repeats that answer. This board only adds what cannot
// wait for QNX: an obstacle that its own sensors see cuts the wheels, also while it slows down with nobody on the line.
#include <Arduino.h>
#include <Preferences.h>

#include "can_bus.h"
#include "car_inputs.h"
#include "demo_frames.h"
#include "manual_drive.h"
#include "motor_rule.h"
#include "motors.h"
#include "pins.h"
#include "remote.h"
#include "remote_link.h"
#include "sensors.h"
#include "takeover_frames.h"

namespace {

constexpr char kFirmware[] = "chaka-test-bench/0.6.0";
constexpr uint32_t kFrameMs = 100;
constexpr uint32_t kWatchMs = 20;  // how often the board looks at its own sensors

Preferences settings;
chaka::Source source = chaka::Source::Knobs;
chaka::Distance typed_laser, typed_ultrasonic;  // only with source sim
chaka::Distance laser, ultrasonic;              // the last readings, from any source
bool muted = false;             // the whole car
bool pilot_silent = false;
bool qnx_off = false;           // pretend the decisions of QNX do not arrive; QNX still hears the car
bool laser_off = false, ultrasonic_off = false;  // pretend a sensor is missing, from either source
uint8_t confidence = 90;        // of the simulated autopilot when the knobs are not in use
chaka::CarStatus car;
chaka::PilotStatus pilot;
chaka::TakeoverDecision decision;
chaka::Freshness decision_seen(chaka::kMotorDecisionMs);  // the LED and the motors agree on what is fresh
chaka::MotorRule motor_rule;
chaka::ManualDrive manual;      // has the last word on the wheels
chaka::Phones phones;
constexpr int kTypedPhone = 1000;  // the one of the serial command "phone": no real one has this number
bool given_by_phone = false;    // a phone gave the car to the autopilot, which has not set off yet
bool given_braked = false;      // it was given with a phone at the controls, by either button, and QNX has not said AUTO yet
bool giving_by_phone = false;   // while manual.giving(): whose press it was
chaka::DriverRequests driver_requests;
uint32_t last_frame = 0, last_log = 0, last_watch = 0;
uint32_t tx_ok = 0, tx_fail = 0;
uint32_t last_drive_us = 0, longest_gap_us = 0, worst_gap_us = 0;  // between two orders to the motors
uint32_t oldest_order_ms = 0;  // that the car still followed, of the phone, since the last line of the log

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

// The LED, the log and the button believe what the motors believe: after a loss, nothing until QNX says DRIVER.
bool decision_fresh(uint32_t now) { return decision_seen.alive(now) && !motor_rule.decisions_lost(); }

bool qnx_says_driver(uint32_t now) {
  return decision_fresh(now) && decision.decision == chaka::Takeover::Driver;
}

void read_distances(uint32_t now) {
  if (source == chaka::Source::Sensors) {
    laser = sensors::laser(now);
    ultrasonic = sensors::ultrasonic(now);
  } else if (source == chaka::Source::Simulated) {
    laser = typed_laser;
    ultrasonic = typed_ultrasonic;
  } else {
    laser = {chaka::knob_distance_mm(knob_mv(pins::BENCH_KNOB_LASER)), true};
    ultrasonic = {chaka::knob_distance_mm(knob_mv(pins::BENCH_KNOB_ULTRASONIC)), true};
  }
  if (laser_off) laser = {};
  if (ultrasonic_off) ultrasonic = {};
}

void send_car(uint32_t now) {
  ++car.counter;
  car.laser_mm = laser.mm;
  car.ultrasonic_mm = ultrasonic.mm;
  car.flags = chaka::car_flags(laser, ultrasonic, source);
  if (motor_rule.tells_obstacle(car.counter)) car.flags |= chaka::kObstacleCut;
  car.driver = driver_requests.now(qnx_says_driver(now), motor_rule.decisions_lost(), now);
  if (driver_requests.by_itself()) car.flags |= chaka::kAsksByItself;
  if (manual.blocked()) car.flags |= chaka::kBlockedByHand;
  send(chaka::pack(car));
}

void send_pilot() {
  pilot.confidence_pct = source == chaka::Source::Knobs
                             ? chaka::knob_confidence_pct(knob_mv(pins::BENCH_KNOB_CONFIDENCE))
                             : confidence;
  ++pilot.counter;
  if (!pilot_silent) send(chaka::pack(pilot));
}

// What QNX says, for the log: the reason, and after a warning the fault that is still there.
void print_decision() {
  Serial.printf("qnx %s (%s", chaka::takeover_name(decision.decision), chaka::takeover_reason_name(decision.reason));
  if (decision.still_wrong != chaka::TakeoverReason::None)
    Serial.printf(", still %s", chaka::takeover_reason_name(decision.still_wrong));
  Serial.printf(")");
}

// QNX hears an obstacle, or that no sensor is left, when it happens and not in the next period.
void watch_the_road(uint32_t now) {
  read_distances(now);
  if (motor_rule.sees(laser, ultrasonic)) send_car(now);
}

// The wheels may wait for the driver while QNX says AUTO: after a reset it did not notice, or with a new source.
bool wheels_wait() {
  return motor_rule.state() == chaka::MotorState::WaitsForDriver && decision.decision == chaka::Takeover::Auto;
}
bool qnx_can_obey() { return wheels_wait() || chaka::button_gives_back(decision); }

void press_driver_button(uint32_t now, bool by_phone = false) {
  if (manual.giving()) {  // as two presses in a hurry: the driver thought better of it
    manual.stop_giving(now);
    Serial.println("driver: pressed again, and keeps the car");
    return;
  }
  // A car that still rolls is never given back: that press is the late answer to the warning, or to whatever stopped it.
  const bool gives = (qnx_says_driver(now) || wheels_wait()) && manual.still();
  const bool answers = decision.reason == chaka::TakeoverReason::NobodyTook;  // that press gives nothing
  // A phone that keeps its seat is at the controls, also while the Wi-Fi is quiet for a moment: it is asked for the brake too.
  const bool with_phone = by_phone || phones.driver() != chaka::Phones::kNobody;
  if (gives && !answers && with_phone) {  // row 8 of manual_drive.h
    const bool braked = manual.braked(now), in_steps = manual.gear() != chaka::Gear::D || manual.hand();
    const bool starts = braked && in_steps && qnx_can_obey() && manual.start_giving(motor_rule, now);
    if (starts) giving_by_phone = by_phone;
    if (starts || !braked || in_steps || motor_rule.sees_obstacle()) {
      Serial.println(starts ? "driver: gives the car, and the lever goes to D first"
                            : braked ? "driver: refused, something is wrong or in the way" : "driver: refused, the brake first");
      return;
    }
  }
  const chaka::DriverRequest asked = driver_requests.press(gives, qnx_can_obey(), now);
  motor_rule.driver(asked);
  given_by_phone = by_phone && asked == chaka::DriverRequest::GiveBack;
  given_braked = with_phone && asked == chaka::DriverRequest::GiveBack && !answers && qnx_can_obey();  // a press QNX will obey
  send_car(now);  // at once: a driver does not wait for the next period
  Serial.printf("driver: %s\n", asked == chaka::DriverRequest::Take ? "takes the control" : "asks QNX to give it back");
}

// The button of the phone is the button of the car.
void phone_says(int who, const char* text, uint32_t now) {
  const int before = phones.driver();
  const chaka::PhoneAsks asks = phones.message(who, text, now, manual);
  if (asks == chaka::PhoneAsks::Press) press_driver_button(now, true);
  if (asks == chaka::PhoneAsks::Refused)
    Serial.printf("at %lu gear %c stays\n", (unsigned long)now, chaka::gear_letter(manual.gear()));
  if (phones.driver() != before)
    Serial.printf("at %lu phone %s\n", (unsigned long)now, phones.driver() == chaka::Phones::kNobody ? "gone" : "drives");
}

void poll_phones(uint32_t now) {
  remote::Message m;
  for (int i = 0; i < 16 && remote::receive(m); ++i) {
    if (!m.closed) phone_says(m.who, m.text, now);
    else if (m.who == phones.driver()) phone_says(m.who, "x", now);
  }
  if (manual.giving() && !manual.goes_on_giving(motor_rule, decision_fresh(now) && qnx_can_obey(), now)) {
    Serial.println("driver: keeps the car, it was not given");
  } else if (manual.shown(now)) {
    manual.stop_giving(now);
    press_driver_button(now, giving_by_phone);
  }
  // The autopilot sets off some time after the press. If the phone is gone by then, nobody is there who wants it to.
  if (motor_rule.state() == chaka::MotorState::Running) given_by_phone = false;
  // The page lets HOLD go when it hears AUTO. A STOP on the way is not AUTO: the brake still has to stay until then.
  if (decision_fresh(now) && decision.decision == chaka::Takeover::Auto) given_braked = false;
  // A brake that is not heard any more is a brake let go: the phone went quiet or left after either button gave the car.
  const bool gone = given_by_phone && !manual.here(now), let_go = given_braked && !manual.braked(now);
  if (gone || let_go) {
    given_by_phone = given_braked = false;
    motor_rule.driver(chaka::DriverRequest::Take);
    driver_requests.withdraw(now);
    send_car(now);
    Serial.println(gone ? "driver: the phone that gave the car back is gone before it started"
                   : manual.here(now) ? "driver: the brake was let go before QNX said AUTO"
                                      : "driver: the brake is not heard any more before QNX said AUTO");
  }
  if (!manual.takes_the_car(motor_rule, decision, now)) return;
  given_by_phone = given_braked = false;
  motor_rule.driver(chaka::DriverRequest::Take);
  if (!driver_requests.take(now)) return;
  send_car(now);
  Serial.println("driver: takes the control, from the phone");
}

void poll_can(uint32_t now) {
  chaka::CanFrame f;
  for (int i = 0; i < 16 && canbus::receive(f, 0); ++i)
    if (!qnx_off && chaka::unpack(f, decision)) {
      decision_seen.seen(now);
      motor_rule.decision(decision, now);
      static chaka::TakeoverDecision last;
      if (decision.decision != last.decision || decision.reason != last.reason || decision.raised != last.raised ||
          decision.still_wrong != last.still_wrong) {
        Serial.printf("at %lu ", (unsigned long)now);
        print_decision();
        Serial.println(decision.raised ? " raised" : "");
      }
      last = decision;
    }
}

// The board LED says who drives: green AUTO (blinking while the car waits for the driver to hand it over), red STOP,
// blue DRIVER, amber no fresh decision, blinking white muted. Blinking amber comes before all that: the hazard lights.
void led(uint32_t now) {
  uint8_t r = 30, g = 18, b = 0;
  if (motor_rule.hazard()) {
    if ((now / 250) % 2) r = g = 0;
  } else if (muted) r = g = b = (now / 250) % 2 ? 20 : 0;
  else if (decision_fresh(now)) {
    r = decision.decision == chaka::Takeover::Stop ? 40 : 0;
    g = decision.decision == chaka::Takeover::Auto ? 40 : 0;
    if (motor_rule.state() == chaka::MotorState::WaitsForDriver && (now / 250) % 2) g = 0;
    b = decision.decision == chaka::Takeover::Driver ? 40 : 0;
  }
  neopixelWrite(pins::BENCH_RGB_LED, r, g, b);
}

void set_muted(bool m) {
  muted = m;
  motor_rule.silence(m);
  Serial.printf("car %s\n", muted ? "SILENT (no frames at all)" : "talking");
}

// Every source starts clean: nothing typed or switched off for the one before stays behind. And the driver has to hand
// the car over again, so wheels that turned on typed distances never go on by themselves with the sensors.
void set_source(chaka::Source s) {
  source = s;
  if (chaka::source_is_remembered(s)) settings.putBool("sensors", s == chaka::Source::Sensors);
  typed_laser = typed_ultrasonic = chaka::typed_distance(900);  // path clear, as in tools/host/fake_car.py
  confidence = 90;
  laser_off = ultrasonic_off = pilot_silent = qnx_off = false;
  if (manual.giving()) manual.stop_giving(millis());
  motor_rule.driver(chaka::DriverRequest::Take);
}

// "laser 200": that sensor measures this from now on, and it answers again if it was off.
bool type_distance(int mm, chaka::Distance& typed, bool& off) {
  const chaka::Distance d = chaka::typed_distance(mm);
  if (source != chaka::Source::Simulated || !d.valid) {
    Serial.println("refused: distances are typed in mm, and only with \"source sim\"");
    return false;
  }
  typed = d;
  off = false;
  return true;
}

// Remembered: the car leaves the desk and its serial port with the speed it was given there.
void set_speed(int left, int right) {
  motor_rule.set_speed(left, right);
  const chaka::Speeds s = motor_rule.speed();
  settings.putUChar("speed_l", s.left);
  settings.putUChar("speed_r", s.right);
  Serial.printf("speed: left %u right %u (limit %u)\n", s.left, s.right, chaka::kSpeedMaxPct);
}

// Wheels in the air. "wheels" is "left", "right" or "both".
bool start_wheel_test(const char* wheels, uint32_t now) {
  chaka::Wheels w;
  if (strcmp(wheels, "left") == 0) w = chaka::Wheels::Left;
  else if (strcmp(wheels, "right") == 0) w = chaka::Wheels::Right;
  else if (strcmp(wheels, "both") == 0) w = chaka::Wheels::Both;
  else return false;
  if (!motor_rule.start_test(w, now))
    Serial.println("refused: the car is silent, or QNX already spoke. Stop the guard, reset this board, try again");
  else
    Serial.printf("wheels %s for %lu s\n", wheels, (unsigned long)(chaka::kWheelTestMs / 1000));
  return true;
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
    int v = 0, w = 0;
    chaka::Source s;
    if (strncmp(line, "source ", 7) == 0 && chaka::source_from_name(line + 7, s)) set_source(s);
    else if (strcmp(line, "laser off") == 0) laser_off = true;
    else if (strcmp(line, "laser on") == 0) laser_off = false;
    else if (strcmp(line, "ultra off") == 0) ultrasonic_off = true;
    else if (strcmp(line, "ultra on") == 0) ultrasonic_off = false;
    else if (sscanf(line, "laser %d", &v) == 1) {
      if (!type_distance(v, typed_laser, laser_off)) continue;
    } else if (sscanf(line, "ultra %d", &v) == 1) {
      if (!type_distance(v, typed_ultrasonic, ultrasonic_off)) continue;
    } else if (strcmp(line, "pilot off") == 0) pilot_silent = true;
    else if (strcmp(line, "pilot on") == 0) pilot_silent = false;
    else if (strcmp(line, "qnx off") == 0) qnx_off = true;
    else if (strcmp(line, "qnx on") == 0) qnx_off = false;
    else if (strcmp(line, "car off") == 0) set_muted(true);
    else if (strcmp(line, "car on") == 0) set_muted(false);
    else if (strcmp(line, "driver") == 0) press_driver_button(now);
    else if (strcmp(line, "wifi") == 0) remote::print_address();
    else if (strncmp(line, "phone ", 6) == 0) {  // as if a phone had sent it; 20 per second, so without an answer
      char text[sizeof(line) + 12];  // with the moment in which it arrives: this phone has no delay
      snprintf(text, sizeof(text), strcmp(line, "phone x") == 0 ? "x" : "%s %lu", line + 6, (unsigned long)now);
      phone_says(kTypedPhone, text, now);
      continue;
    }
    else if (sscanf(line, "conf %d", &v) == 1 && v >= 0 && v <= 100) confidence = static_cast<uint8_t>(v);
    else if (sscanf(line, "speed %d %d", &v, &w) == 2) set_speed(v, w);
    else if (sscanf(line, "speed %d", &v) == 1) set_speed(v, v);
    else if (strcmp(line, "wheels stop") == 0) motor_rule.stop_test();
    else if (strncmp(line, "wheels ", 7) == 0 && start_wheel_test(line + 7, now)) continue;
    else {
      Serial.println("commands: source knobs|sensors|sim | laser on|off|<mm> | ultra on|off|<mm> (mm only with sim) | "
                     "pilot on|off | qnx on|off (its decisions arrive or not) | car on|off | driver | wifi | phone <message of remote_link.h> | conf <0-100> (the knobs have their own) | speed <0-80> [right] | "
                     "wheels left|right|both|stop (in the air, only before QNX speaks)");
      continue;
    }
    Serial.printf("ok %s\n", line);
  }
}

chaka::PressDetector driver_button, mute_button;

bool is_down(int button_pin) { return digitalRead(button_pin) == LOW; }  // push buttons to GND

void print_distance(const char* name, uint16_t mm, uint8_t valid) {
  if (valid) Serial.printf(" %s %u", name, mm);
  else Serial.printf(" %s missing", name);
}

// The record of each case of one sensor alone (rows 10 to 12 of manual_drive.h), when it ends: what each sensor saw at the
// start and at the end, the presses that moved the car, and how long it had power forward. With no encoder, that time and
// how much nearer the sensor that sees it got are how far the car went.
void print_case(const chaka::AloneCase& k) {
  Serial.printf("at %lu one sensor: %s for %lu ms, from", (unsigned long)k.ended_ms, chaka::alone_name(k.kind),
                (unsigned long)(k.ended_ms - k.began_ms));
  print_distance("laser", k.laser_first.mm, k.laser_first.valid);
  print_distance("ultrasonic", k.ultrasonic_first.mm, k.ultrasonic_first.valid);
  Serial.printf(" to");
  print_distance("laser", k.laser_last.mm, k.laser_last.valid);
  print_distance("ultrasonic", k.ultrasonic_last.mm, k.ultrasonic_last.valid);
  Serial.printf(", %u presses, %lu ms forward%s\n", k.presses, (unsigned long)k.forward_ms, k.capped ? ", capped" : "");
}

}  // namespace

void setup() {
  motors::begin();  // before anything else: the wheels stay still while the board starts
  Serial.setTxBufferSize(1024);  // a status line must not stop loop() while it leaves at 115200 baud
  Serial.begin(115200);
  delay(300);
  Serial.printf("{\"t\":\"hello\",\"fw\":\"%s\"}\n", kFirmware);
  pinMode(pins::BENCH_DRIVER_BUTTON, INPUT_PULLUP);
  pinMode(pins::BENCH_MUTE_BUTTON, INPUT_PULLUP);
  settings.begin("chaka", false);
  source = settings.getBool("sensors", false) ? chaka::Source::Sensors : chaka::Source::Knobs;
  motor_rule.set_speed(settings.getUChar("speed_l", chaka::kSpeedStartPct),
                       settings.getUChar("speed_r", chaka::kSpeedStartPct));
  if (!sensors::begin()) Serial.println("sensors: task FAILED");
  canbus::begin(canbus::kMode, pins::CAN_TX, pins::CAN_RX, pins::CAN_BITRATE);
  if (remote::begin()) remote::print_address();
  else Serial.println("remote: the Wi-Fi of the car did not start: no driving from a phone");
}

void loop() {
  const uint32_t now = millis();
  canbus::service();
  poll_can(now);
  handle_serial(now);
  if (driver_button.pressed(is_down(pins::BENCH_DRIVER_BUTTON), now)) press_driver_button(now);
  if (mute_button.pressed(is_down(pins::BENCH_MUTE_BUTTON), now)) set_muted(!muted);

  if (now - last_watch >= kWatchMs) {
    last_watch = now;
    watch_the_road(now);
  }
  // The clock again: if something above took its time, an order that was fresh may not be, and the wheels may have stopped.
  const uint32_t then = millis();
  poll_phones(then);
  const chaka::Turning turning = manual.update(motor_rule, then);
  motors::drive(turning);
  if (manual.age_ms(then) > oldest_order_ms) oldest_order_ms = manual.age_ms(then);
  const uint32_t now_us = micros();
  if (last_drive_us != 0 && now_us - last_drive_us > longest_gap_us) longest_gap_us = now_us - last_drive_us;
  last_drive_us = now_us;
  static chaka::MotorState last_state = chaka::MotorState::NoFreshDecision;
  if (manual.state() != last_state) {  // on the clock of the board: rehearse.py measures with it
    last_state = manual.state();
    Serial.printf("at %lu motors %s\n", (unsigned long)now, chaka::motor_state_name(last_state));
  }
  static uint8_t last_cut = 0;
  if (manual.cuts() != last_cut) {
    last_cut = manual.cuts();
    Serial.printf("at %lu cut %u\n", (unsigned long)now, last_cut);
  }
  static chaka::Gear last_gear = chaka::Gear::P;
  if (manual.gear() != last_gear) {
    last_gear = manual.gear();
    Serial.printf("at %lu gear %c\n", (unsigned long)now, chaka::gear_letter(last_gear));
  }
  chaka::AloneCase alone_case;
  if (manual.closed_case(alone_case)) print_case(alone_case);

  if (now - last_frame >= kFrameMs) {
    last_frame = now;
    send_car(now);
    send_pilot();
    led(now);
    char view[chaka::kViewSize];
    chaka::write_view(view, sizeof(view), chaka::car_view(decision, decision_fresh(now), motor_rule.heard_qnx(), manual, now));
    remote::publish(view, phones.driver());
  }
  if (now - last_log >= 1000) {
    last_log = now;
    const canbus::Health h = canbus::health();
    const bool fresh = decision_fresh(now);
    Serial.printf("stat %s", chaka::source_name(source));
    print_distance("laser", car.laser_mm, car.flags & chaka::kLaserValid);
    print_distance("ultra", car.ultrasonic_mm, car.flags & chaka::kUltrasonicValid);
    Serial.printf(" conf %u driver %u ", pilot.confidence_pct, (unsigned)car.driver);
    if (fresh) print_decision();
    else Serial.printf("qnx UNSURE (no fresh decision)");
    if (fresh && decision.seconds_left != 0) Serial.printf(" %u s left", decision.seconds_left);
    Serial.printf(" tx %lu fail %lu bus %u tec %u rec %u%s%s\n", (unsigned long)tx_ok, (unsigned long)tx_fail,
                  (unsigned)h.state, h.tx_err, h.rx_err, muted ? " SILENT" : "", pilot_silent ? " pilot silent" : "");
    const chaka::Speeds s = motor_rule.speed();
    Serial.printf("motors %s, speed %u/%u, now %d/%d%s\n", chaka::motor_state_name(manual.state()), s.left, s.right,
                  turning.left, turning.right, motor_rule.hazard() ? ", hazard lights" : "");
    if (longest_gap_us > worst_gap_us) worst_gap_us = longest_gap_us;
    Serial.printf("remote %d connected, gear %c, free heap %lu, longest gap between two orders to the motors %lu us, "
                  "%lu since the start, oldest order of the phone %lu ms of %lu\n",
                  remote::phones(), chaka::gear_letter(manual.gear()), (unsigned long)ESP.getFreeHeap(),
                  (unsigned long)longest_gap_us, (unsigned long)worst_gap_us, (unsigned long)oldest_order_ms,
                  (unsigned long)chaka::kRemoteLostMs);
    longest_gap_us = oldest_order_ms = 0;
  }
  delay(1);
}
