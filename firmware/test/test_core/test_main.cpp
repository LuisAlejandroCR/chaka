// test_main.cpp: host unit tests of lib/chaka_core (wire format, frames of both demos, bench inputs, motor rule, announced state). Run: pio test -e native
#include <string.h>

#include <initializer_list>

#include <unity.h>

#include "announce.h"
#include "car_inputs.h"
#include "demo_frames.h"
#include "chaka_wire.h"
#include "motor_rule.h"
#include "takeover_frames.h"

using namespace chaka;

void setUp() {}
void tearDown() {}

static void test_hello_roundtrip() {
  uint8_t buf[kMaxMsgLen];
  const size_t n = encode_hello(7, buf, sizeof(buf));
  TEST_ASSERT_EQUAL(kHeaderLen, n);
  Message m;
  TEST_ASSERT_EQUAL(DecodeError::None, decode(buf, n, m));
  TEST_ASSERT_EQUAL(MsgType::Hello, m.type);
  TEST_ASSERT_EQUAL_UINT32(7, m.seq);
}

static void test_frame_roundtrip_and_layout() {
  CanFrame f;
  f.id = 0x110;
  f.dlc = 3;
  f.data[0] = 0xAA;
  f.data[1] = 0xBB;
  f.data[2] = 0xCC;
  f.data[3] = 0xEE;  // beyond dlc: must not travel
  uint8_t buf[kMaxMsgLen];
  const size_t n = encode_frame(MsgType::CanRx, 0x01020304, f, buf, sizeof(buf));
  TEST_ASSERT_EQUAL(21, n);
  const uint8_t expect[21] = {'C', 'H', 1, 2, 0x04, 0x03, 0x02, 0x01, 0x10, 0x01, 0, 0, 3, 0xAA, 0xBB, 0xCC, 0, 0, 0, 0, 0};
  TEST_ASSERT_EQUAL_UINT8_ARRAY(expect, buf, 21);
  Message m;
  TEST_ASSERT_EQUAL(DecodeError::None, decode(buf, n, m));
  TEST_ASSERT_EQUAL(MsgType::CanRx, m.type);
  TEST_ASSERT_EQUAL_UINT32(0x110, m.frame.id);
  TEST_ASSERT_FALSE(m.frame.extended);
  TEST_ASSERT_EQUAL_UINT8(3, m.frame.dlc);
  TEST_ASSERT_EQUAL_UINT8(0, m.frame.data[3]);
}

static void test_extended_and_remote_flags() {
  CanFrame f;
  f.id = 0x18FF50E5;
  f.extended = true;
  f.remote = true;
  f.dlc = 8;
  uint8_t buf[kMaxMsgLen];
  const size_t n = encode_frame(MsgType::CanTx, 1, f, buf, sizeof(buf));
  TEST_ASSERT_EQUAL(21, n);
  TEST_ASSERT_EQUAL_HEX8(0xD8, buf[11]);  // 0x18 | extended | remote
  Message m;
  TEST_ASSERT_EQUAL(DecodeError::None, decode(buf, n, m));
  TEST_ASSERT_TRUE(m.frame.extended);
  TEST_ASSERT_TRUE(m.frame.remote);
  TEST_ASSERT_EQUAL_HEX32(0x18FF50E5, m.frame.id);
}

static void test_encode_rejects_bad_input() {
  uint8_t buf[kMaxMsgLen];
  CanFrame f;
  f.dlc = 9;
  TEST_ASSERT_EQUAL(0, encode_frame(MsgType::CanRx, 0, f, buf, sizeof(buf)));
  f.dlc = 1;
  f.id = 0x800;  // 12 bits without the extended flag
  TEST_ASSERT_EQUAL(0, encode_frame(MsgType::CanRx, 0, f, buf, sizeof(buf)));
  f.id = 1;
  TEST_ASSERT_EQUAL(0, encode_frame(MsgType::Status, 0, f, buf, sizeof(buf)));
  TEST_ASSERT_EQUAL(0, encode_frame(MsgType::CanRx, 0, f, buf, 10));
}

static void test_decode_rejects_bad_input() {
  uint8_t buf[kMaxMsgLen];
  CanFrame f;
  f.id = 0x123;
  f.dlc = 2;
  const size_t n = encode_frame(MsgType::CanTx, 0, f, buf, sizeof(buf));
  Message m;
  TEST_ASSERT_EQUAL(DecodeError::TooShort, decode(buf, 5, m));
  TEST_ASSERT_EQUAL(DecodeError::BadLength, decode(buf, n - 1, m));
  uint8_t bad[kMaxMsgLen];
  memcpy(bad, buf, n);
  bad[0] = 'X';
  TEST_ASSERT_EQUAL(DecodeError::BadMagic, decode(bad, n, m));
  memcpy(bad, buf, n);
  bad[2] = 2;
  TEST_ASSERT_EQUAL(DecodeError::BadVersion, decode(bad, n, m));
  memcpy(bad, buf, n);
  bad[3] = 9;
  TEST_ASSERT_EQUAL(DecodeError::BadType, decode(bad, n, m));
  memcpy(bad, buf, n);
  bad[12] = 9;
  TEST_ASSERT_EQUAL(DecodeError::BadDlc, decode(bad, n, m));
  TEST_ASSERT_EQUAL(DecodeError::TooShort, decode(nullptr, 0, m));
}

static void test_status_roundtrip() {
  GatewayStatus s;
  s.bus_state = BusState::BusOff;
  s.tx_err = 255;
  s.rx_err = 12;
  s.rx_frames = 100000;
  s.tx_frames = 42;
  s.dropped = 3;
  s.uptime_ms = 0xDEADBEEF;
  uint8_t buf[kMaxMsgLen];
  const size_t n = encode_status(9, s, buf, sizeof(buf));
  TEST_ASSERT_EQUAL(28, n);
  Message m;
  TEST_ASSERT_EQUAL(DecodeError::None, decode(buf, n, m));
  TEST_ASSERT_EQUAL(BusState::BusOff, m.status.bus_state);
  TEST_ASSERT_EQUAL_UINT8(255, m.status.tx_err);
  TEST_ASSERT_EQUAL_UINT32(100000, m.status.rx_frames);
  TEST_ASSERT_EQUAL_HEX32(0xDEADBEEF, m.status.uptime_ms);
}

static void test_bms_status_pack() {
  BmsStatus s;
  s.state = BmsState::Charging;
  s.soc_pct = 87;
  s.pack_dv = 523;
  s.current_da = -15;
  s.max_temp_c = -5;
  s.counter = 200;
  const CanFrame f = pack(s);
  TEST_ASSERT_EQUAL_UINT32(kIdBmsStatus, f.id);
  TEST_ASSERT_EQUAL_UINT8(8, f.dlc);
  TEST_ASSERT_EQUAL_UINT8(35, f.data[6]);
  BmsStatus o;
  TEST_ASSERT_TRUE(unpack(f, o));
  TEST_ASSERT_EQUAL(BmsState::Charging, o.state);
  TEST_ASSERT_EQUAL_UINT8(87, o.soc_pct);
  TEST_ASSERT_EQUAL_UINT16(523, o.pack_dv);
  TEST_ASSERT_EQUAL_INT16(-15, o.current_da);
  TEST_ASSERT_EQUAL_INT16(-5, o.max_temp_c);
  TEST_ASSERT_EQUAL_UINT8(200, o.counter);
}

static void test_unpack_checks_id_and_dlc() {
  GuardDecision d;
  d.decision = Decision::Allow;
  d.reason = Reason::Handshake;
  CanFrame f = pack(d);
  BmsStatus s;
  TEST_ASSERT_FALSE(unpack(f, s));  // wrong id
  GuardDecision o;
  f.dlc = 2;
  TEST_ASSERT_FALSE(unpack(f, o));  // wrong dlc
  f.dlc = 3;
  f.data[0] = 7;
  TEST_ASSERT_FALSE(unpack(f, o));  // decision out of range
  f.data[0] = 1;
  TEST_ASSERT_TRUE(unpack(f, o));
  TEST_ASSERT_EQUAL(Reason::Handshake, o.reason);
}

static void test_request_and_ack_roundtrip() {
  ChargeRequest r;
  r.cmd = ChargeCmd::Start;
  r.current_da = 50;
  r.counter = 9;
  ChargeRequest ro;
  TEST_ASSERT_TRUE(unpack(pack(r), ro));
  TEST_ASSERT_EQUAL(ChargeCmd::Start, ro.cmd);
  TEST_ASSERT_EQUAL_UINT16(50, ro.current_da);
  BmsAck a;
  a.counter = 9;
  a.result = AckResult::Reject;
  a.faults = kFaultOverTemp;
  BmsAck ao;
  TEST_ASSERT_TRUE(unpack(pack(a), ao));
  TEST_ASSERT_EQUAL(AckResult::Reject, ao.result);
  TEST_ASSERT_EQUAL_UINT8(kFaultOverTemp, ao.faults);
}

static void test_freshness() {
  Freshness f(500);
  TEST_ASSERT_FALSE(f.alive(0));  // never seen = stale
  f.seen(1000);
  TEST_ASSERT_TRUE(f.alive(1499));
  TEST_ASSERT_FALSE(f.alive(1500));
  f.seen(0xFFFFFF00u);  // millis() about to wrap
  TEST_ASSERT_TRUE(f.alive(0x00000010u));
  TEST_ASSERT_EQUAL_UINT32(0x110, f.age_ms(0x00000010u));
  f.reset();
  TEST_ASSERT_FALSE(f.alive(0x00000010u));
}

static void test_announce_state() {
  TEST_ASSERT_EQUAL(Announce::Unsure, announce_state(false, false, false, Decision::Allow));
  TEST_ASSERT_EQUAL(Announce::Lost, announce_state(false, true, true, Decision::Allow));
  TEST_ASSERT_EQUAL(Announce::Unsure, announce_state(true, true, false, Decision::Allow));
  TEST_ASSERT_EQUAL(Announce::Charge, announce_state(true, true, true, Decision::Allow));
  TEST_ASSERT_EQUAL(Announce::Block, announce_state(true, true, true, Decision::Block));
  TEST_ASSERT_EQUAL(Announce::Unsure, announce_state(true, true, true, Decision::Unknown));
  TEST_ASSERT_EQUAL_STRING("QNX LOST", announce_name(Announce::Lost));
}

static void test_car_status_layout() {
  CarStatus s;
  s.laser_mm = 0x0384;
  s.ultrasonic_mm = 0x00C8;
  s.flags = kLaserValid | kUltrasonicValid;
  s.driver = DriverRequest::Take;
  s.counter = 5;
  const CanFrame f = pack(s);
  const uint8_t wire[7] = {0x84, 0x03, 0xC8, 0x00, 0x03, 0x01, 0x05};  // the same bytes tools/host/fake_car.py sends
  TEST_ASSERT_EQUAL_UINT32(0x120, f.id);
  TEST_ASSERT_EQUAL_UINT8(7, f.dlc);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(wire, f.data, 7);
  CarStatus o;
  TEST_ASSERT_TRUE(unpack(f, o));
  TEST_ASSERT_EQUAL_UINT16(900, o.laser_mm);
  TEST_ASSERT_EQUAL_UINT16(200, o.ultrasonic_mm);
  TEST_ASSERT_EQUAL(DriverRequest::Take, o.driver);
}

static void test_takeover_frames_refuse_bad_input() {
  TakeoverDecision d;
  d.decision = Takeover::Auto;
  d.reason = TakeoverReason::PathClear;
  CanFrame f = pack(d);
  TakeoverDecision o;
  TEST_ASSERT_TRUE(unpack(f, o));
  TEST_ASSERT_EQUAL(Takeover::Auto, o.decision);
  f.data[0] = 3;
  TEST_ASSERT_FALSE(unpack(f, o));
  f.data[0] = 1;
  f.data[1] = 9;
  TEST_ASSERT_FALSE(unpack(f, o));
  PilotStatus p;
  p.confidence_pct = 101;
  PilotStatus po;
  TEST_ASSERT_FALSE(unpack(pack(p), po));
  GuardDecision battery;
  TEST_ASSERT_FALSE(unpack(pack(d), battery));  // the two demos never read each other's decision
}

static void test_knobs() {
  TEST_ASSERT_EQUAL_UINT16(0, knob_distance_mm(0));
  TEST_ASSERT_EQUAL_UINT16(750, knob_distance_mm(1550));
  TEST_ASSERT_EQUAL_UINT16(1500, knob_distance_mm(3300));
  TEST_ASSERT_EQUAL_UINT8(0, knob_confidence_pct(0));
  TEST_ASSERT_EQUAL_UINT8(100, knob_confidence_pct(5000));
}

static void test_sensor_readings() {
  TEST_ASSERT_TRUE(laser_distance(250).valid);
  TEST_ASSERT_EQUAL_UINT16(250, laser_distance(250).mm);
  TEST_ASSERT_EQUAL_UINT16(kFarMm, laser_distance(8190).mm);             // no target: far, and valid
  TEST_ASSERT_FALSE(ultrasonic_distance(false, false, 0).valid);          // unplugged: no pulse at all
  TEST_ASSERT_TRUE(ultrasonic_distance(true, false, 12000).valid);        // no echo in range: far
  TEST_ASSERT_EQUAL_UINT16(kFarMm, ultrasonic_distance(true, false, 12000).mm);
  TEST_ASSERT_EQUAL_UINT16(200, ultrasonic_distance(true, true, 1167).mm);  // 1.167 ms there and back is 20 cm
}

static void test_typed_distances() {
  TEST_ASSERT_TRUE(typed_distance(0).valid);
  TEST_ASSERT_EQUAL_UINT16(200, typed_distance(200).mm);
  TEST_ASSERT_EQUAL_UINT16(kFarMm, typed_distance(70000).mm);  // no wrap around into a near one
  TEST_ASSERT_FALSE(typed_distance(-1).valid);
}

static void test_sources() {
  Source s = Source::Knobs;
  TEST_ASSERT_TRUE(source_from_name("sim", s));
  TEST_ASSERT_EQUAL(Source::Simulated, s);
  TEST_ASSERT_FALSE(source_from_name("simulated", s));
  TEST_ASSERT_FALSE(source_from_name("", s));
  TEST_ASSERT_EQUAL(Source::Simulated, s);  // a bad name leaves it untouched
  TEST_ASSERT_EQUAL_STRING("sensors", source_name(Source::Sensors));

  // A reset goes back to a remembered source, and typed distances never pass for readings of real sensors.
  TEST_ASSERT_TRUE(source_is_remembered(Source::Knobs));
  TEST_ASSERT_TRUE(source_is_remembered(Source::Sensors));
  TEST_ASSERT_FALSE(source_is_remembered(Source::Simulated));
  const Distance near = typed_distance(200), missing;
  TEST_ASSERT_EQUAL_UINT8(kLaserValid | kUltrasonicValid, car_flags(near, near, Source::Simulated));
  TEST_ASSERT_EQUAL_UINT8(kUltrasonicValid, car_flags(missing, near, Source::Knobs));
  TEST_ASSERT_EQUAL_UINT8(kLaserValid | kFromSensors, car_flags(near, missing, Source::Sensors));
}

static void test_one_press_is_always_enough() {
  DriverRequests r;
  TEST_ASSERT_EQUAL(DriverRequest::None, r.now(true, false, 0));                // a car that starts asks for nothing
  TEST_ASSERT_EQUAL(DriverRequest::GiveBack, r.press(true, true, 1000));       // it starts with the driver in QNX
  TEST_ASSERT_EQUAL(DriverRequest::Take, r.press(false, false, 3000));          // QNX says AUTO: the driver takes it
  TEST_ASSERT_EQUAL(DriverRequest::GiveBack, r.press(true, true, 5000));
  // Handed over, then a fault took the car away from the autopilot: one press again, not two.
  TEST_ASSERT_EQUAL(DriverRequest::GiveBack, r.press(true, true, 9000));
  TEST_ASSERT_EQUAL(DriverRequest::Take, r.press(false, false, 12000));
  TEST_ASSERT_EQUAL(DriverRequest::Take, r.press(false, false, 14000));         // QNX did not hear the first one
}

static void test_give_back_does_not_stay() {
  for (const bool qnx_says_driver : {true, false}) {
    DriverRequests r;
    r.press(true, true, 1000);
    for (uint32_t t = 1000; t < 1000 + kGiveBackMs; t += 100)
      TEST_ASSERT_EQUAL(DriverRequest::GiveBack, r.now(qnx_says_driver, false, t));
    TEST_ASSERT_EQUAL(DriverRequest::None, r.now(qnx_says_driver, false, 1000 + kGiveBackMs));
    TEST_ASSERT_EQUAL(DriverRequest::None, r.now(qnx_says_driver, false, 900));  // not even when the clock wraps around
  }
  TEST_ASSERT_GREATER_OR_EQUAL(300, kGiveBackMs);                        // three frames, for the ones that get lost
  TEST_ASSERT_LESS_OR_EQUAL(kButtonRestMs, kGiveBackMs + 200);           // and two without it before the next press
}

static void test_take_stays_until_qnx_says_driver() {
  DriverRequests r;
  r.press(false, false, 1000);
  for (uint32_t t = 1000; t < 60000; t += 100) TEST_ASSERT_EQUAL(DriverRequest::Take, r.now(false, false, t));
  TEST_ASSERT_EQUAL(DriverRequest::None, r.now(true, false, 60000));
  TEST_ASSERT_EQUAL(DriverRequest::None, r.now(false, false, 60100));           // done: it does not come back later
}

// Pressed to give the car back, and pressed again while QNX still waits for things to settle and says DRIVER.
static void test_second_press_takes_the_car_again() {
  DriverRequests r;
  TEST_ASSERT_EQUAL(DriverRequest::GiveBack, r.press(true, true, 1000));
  TEST_ASSERT_EQUAL(DriverRequest::Take, r.press(true, true, 1530));           // as soon as the button allows it
  for (uint32_t t = 1530; t < 2530; t += 100)                            // that DRIVER is the one from before
    TEST_ASSERT_EQUAL(DriverRequest::Take, r.now(true, false, t));
  TEST_ASSERT_EQUAL(DriverRequest::None, r.now(true, false, 2530));
  TEST_ASSERT_EQUAL(DriverRequest::GiveBack, r.press(true, true, 2531));       // one press still gives it back
  TEST_ASSERT_EQUAL(DriverRequest::GiveBack, r.press(true, true, 3531));       // a second later it is a press of its own
}

// A press during a fault does nothing, so there is nothing to undo: the next one gives the car back, however soon.
static void test_a_press_qnx_could_not_obey_is_not_undone() {
  DriverRequests r;
  TEST_ASSERT_EQUAL(DriverRequest::GiveBack, r.press(true, false, 1000));      // the fault is still there
  TEST_ASSERT_EQUAL(DriverRequest::GiveBack, r.press(true, false, 1530));      // and still
  TEST_ASSERT_EQUAL(DriverRequest::GiveBack, r.press(true, true, 2100));       // gone: this one counts
  TEST_ASSERT_EQUAL(DriverRequest::Take, r.press(true, true, 2700));           // and this one thinks better of it
  TEST_ASSERT_EQUAL(DriverRequest::GiveBack, r.press(true, true, 3300));       // a Take is never undone
  TEST_ASSERT_EQUAL(DriverRequest::Take, r.press(true, false, 3900));          // a fault right after the good press
}

// The car stopped hearing QNX, and QNX may not know: the car says it, until QNX answers DRIVER.
static void test_lost_decisions_ask_for_the_driver() {
  DriverRequests r;
  for (uint32_t t = 0; t < 5000; t += 100) TEST_ASSERT_EQUAL(DriverRequest::Take, r.now(false, true, t));
  TEST_ASSERT_EQUAL(DriverRequest::Take, r.now(false, false, 5000));     // even if the loss itself is over
  TEST_ASSERT_EQUAL(DriverRequest::None, r.now(true, false, 5100));
  TEST_ASSERT_EQUAL(DriverRequest::GiveBack, r.press(true, true, 7000));       // one press
  TEST_ASSERT_EQUAL(DriverRequest::GiveBack, r.now(true, false, 7000));
  TEST_ASSERT_EQUAL(DriverRequest::Take, r.now(false, true, 7100));      // lost in the middle of giving it back
}

static void test_press_needs_to_hold() {
  PressDetector b;
  TEST_ASSERT_FALSE(b.pressed(false, 0));
  TEST_ASSERT_FALSE(b.pressed(true, 100));    // a spike: down for 5 ms
  TEST_ASSERT_FALSE(b.pressed(false, 105));
  TEST_ASSERT_FALSE(b.pressed(false, 200));
  TEST_ASSERT_FALSE(b.pressed(true, 300));
  TEST_ASSERT_FALSE(b.pressed(true, 329));
  TEST_ASSERT_TRUE(b.pressed(true, 330));     // held: one press
  TEST_ASSERT_FALSE(b.pressed(true, 2000));   // and only one, however long it stays down
  TEST_ASSERT_FALSE(b.pressed(false, 2100));
  TEST_ASSERT_FALSE(b.pressed(false, 2600));  // up for half a second: ready for another
  TEST_ASSERT_FALSE(b.pressed(true, 2700));
  TEST_ASSERT_TRUE(b.pressed(true, 2730));
}

// Seen on the real board: a button not well pushed into the breadboard gave the control back and took it again.
static void test_loose_button_counts_once() {
  PressDetector b;
  TEST_ASSERT_FALSE(b.pressed(true, 100));
  TEST_ASSERT_TRUE(b.pressed(true, 130));
  TEST_ASSERT_FALSE(b.pressed(false, 400));  // the contact opens under the finger, for less than half a second
  TEST_ASSERT_FALSE(b.pressed(false, 890));
  TEST_ASSERT_FALSE(b.pressed(true, 895));
  TEST_ASSERT_FALSE(b.pressed(true, 1200));
  TEST_ASSERT_FALSE(b.pressed(false, 1300));  // the finger is gone
  TEST_ASSERT_FALSE(b.pressed(false, 1800));
  TEST_ASSERT_FALSE(b.pressed(true, 1900));
  TEST_ASSERT_TRUE(b.pressed(true, 1930));  // a press of its own
}

// What QNX would send next: each decision with a new counter.
static TakeoverDecision says(Takeover t) {
  static uint8_t counter = 0;
  TakeoverDecision d;
  d.decision = t;
  d.counter = ++counter;
  return d;
}

// A car that is moving at time 1000: QNX said AUTO and the driver handed it over.
static MotorRule moving_car() {
  MotorRule r;
  r.driver(DriverRequest::GiveBack);
  r.decision(says(Takeover::Auto), 1000);
  TEST_ASSERT_EQUAL(Wheels::Both, r.update(1000));
  TEST_ASSERT_EQUAL(MotorState::Running, r.state());
  return r;
}

static void test_motors_start_stopped() {
  MotorRule r;
  TEST_ASSERT_EQUAL(MotorState::NoFreshDecision, r.state());
  TEST_ASSERT_EQUAL(Wheels::None, r.update(0));
  TEST_ASSERT_EQUAL(Wheels::None, r.update(5000));
  r.driver(DriverRequest::GiveBack);  // the driver alone moves nothing
  TEST_ASSERT_EQUAL(Wheels::None, r.update(5001));
  TEST_ASSERT_EQUAL(MotorState::NoFreshDecision, r.state());
}

static void test_motors_wait_for_the_driver_after_a_reset() {
  MotorRule r;  // a board that just started, while QNX keeps saying AUTO
  for (uint32_t t = 0; t < 5000; t += 200) {
    r.decision(says(Takeover::Auto), t);
    TEST_ASSERT_EQUAL(Wheels::None, r.update(t));
    TEST_ASSERT_EQUAL(MotorState::WaitsForDriver, r.state());
  }
  r.driver(DriverRequest::GiveBack);
  r.decision(says(Takeover::Auto), 5000);
  TEST_ASSERT_EQUAL(Wheels::Both, r.update(5000));
}

static void test_motors_stop_when_qnx_says_so() {
  for (const Takeover t : {Takeover::Stop, Takeover::Driver}) {
    MotorRule r = moving_car();
    r.decision(says(t), 1200);
    TEST_ASSERT_EQUAL(Wheels::None, r.update(1200));
    TEST_ASSERT_EQUAL(MotorState::NotAuto, r.state());
    r.decision(says(Takeover::Auto), 1400);  // the way is clear again
    TEST_ASSERT_EQUAL(Wheels::Both, r.update(1400));
  }
}

static void test_motors_stop_on_silence() {
  MotorRule r = moving_car();
  TEST_ASSERT_EQUAL(Wheels::Both, r.update(1000 + kMotorDecisionMs - 1));
  TEST_ASSERT_EQUAL(Wheels::None, r.update(1000 + kMotorDecisionMs));
  TEST_ASSERT_EQUAL(MotorState::NoFreshDecision, r.state());
  TEST_ASSERT_EQUAL(Wheels::None, r.update(1000));  // the clock wrapped around: the old AUTO does not come back
}

// The decisions stop and come back while QNX goes on saying AUTO, because it still hears the car.
static void test_lost_decisions_need_the_driver() {
  for (const bool noticed : {true, false}) {  // false: the late decision comes before anybody looked at the clock
    MotorRule r = moving_car();
    TEST_ASSERT_FALSE(r.decisions_lost());
    if (noticed) {
      TEST_ASSERT_EQUAL(Wheels::None, r.update(1000 + kMotorDecisionMs));
      TEST_ASSERT_TRUE(r.decisions_lost());
    }
    for (uint32_t t = 1000 + kMotorDecisionMs; t < 5000; t += 200) {
      r.decision(says(Takeover::Auto), t);
      TEST_ASSERT_EQUAL(Wheels::None, r.update(t));
      TEST_ASSERT_EQUAL(MotorState::NoFreshDecision, r.state());  // an AUTO from before QNX knew: not believed
      TEST_ASSERT_TRUE(r.decisions_lost());
    }
    r.decision(says(Takeover::Stop), 5000);
    TEST_ASSERT_EQUAL(Wheels::None, r.update(5000));
    TEST_ASSERT_TRUE(r.decisions_lost());
    r.decision(says(Takeover::Driver), 5200);  // now it knows
    TEST_ASSERT_FALSE(r.decisions_lost());
    r.decision(says(Takeover::Auto), 5400);
    TEST_ASSERT_EQUAL(Wheels::None, r.update(5400));
    TEST_ASSERT_EQUAL(MotorState::WaitsForDriver, r.state());
    r.driver(DriverRequest::GiveBack);
    r.decision(says(Takeover::Auto), 5600);
    TEST_ASSERT_EQUAL(Wheels::Both, r.update(5600));
  }
}

static void test_one_press_at_power_on() {
  MotorRule r;
  TEST_ASSERT_EQUAL(Wheels::None, r.update(60000));  // QNX takes its time to start: that is not a loss
  TEST_ASSERT_FALSE(r.decisions_lost());
  r.driver(DriverRequest::GiveBack);
  TEST_ASSERT_EQUAL(Wheels::None, r.update(90000));
  r.decision(says(Takeover::Auto), 90000);
  TEST_ASSERT_EQUAL(Wheels::Both, r.update(90000));
}

static void test_motors_need_a_living_sender() {
  MotorRule r = moving_car();
  TakeoverDecision stuck = says(Takeover::Auto);
  r.decision(stuck, 1200);
  for (uint32_t t = 1300; t < 1200 + kMotorDecisionMs; t += 100) r.decision(stuck, t);
  TEST_ASSERT_EQUAL(Wheels::None, r.update(1200 + kMotorDecisionMs));  // same counter: not a sign of life
  r = moving_car();
  stuck = says(Takeover::Auto);
  r.decision(stuck, 1200);
  stuck.decision = Takeover::Stop;  // a STOP counts even with a repeated counter
  r.decision(stuck, 1250);
  TEST_ASSERT_EQUAL(Wheels::None, r.update(1250));
  stuck.decision = Takeover::Auto;  // and the repeated AUTO after it does not move the car again
  r.decision(stuck, 1300);
  TEST_ASSERT_EQUAL(Wheels::None, r.update(1300));
}

static void test_driver_stops_the_motors_at_once() {
  MotorRule r = moving_car();
  r.driver(DriverRequest::Take);
  TEST_ASSERT_EQUAL(Wheels::None, r.update(1001));
  r.decision(says(Takeover::Auto), 1010);  // sent before QNX knew about the press
  TEST_ASSERT_EQUAL(Wheels::None, r.update(1010));
  r = moving_car();
  r.driver(DriverRequest::Take);
  r.driver(DriverRequest::GiveBack);
  TEST_ASSERT_EQUAL(Wheels::None, r.update(1002));  // it takes a new AUTO
  r.decision(says(Takeover::Auto), 1200);
  TEST_ASSERT_EQUAL(Wheels::Both, r.update(1200));
}

static void test_silenced_car_does_not_move() {
  MotorRule r = moving_car();
  r.silence(true);
  r.decision(says(Takeover::Auto), 1100);
  TEST_ASSERT_EQUAL(Wheels::None, r.update(1100));
  TEST_ASSERT_EQUAL(MotorState::Silenced, r.state());
  TEST_ASSERT_FALSE(MotorRule(r).start_test(Wheels::Both, 1100));
  r.silence(false);
  TEST_ASSERT_EQUAL(Wheels::None, r.update(1101));
  r.decision(says(Takeover::Auto), 1300);
  TEST_ASSERT_EQUAL(Wheels::Both, r.update(1300));
}

static void test_wheel_test_ends_by_itself() {
  MotorRule r;
  TEST_ASSERT_TRUE(r.start_test(Wheels::Left, 100));
  TEST_ASSERT_EQUAL(Wheels::Left, r.update(100));
  TEST_ASSERT_EQUAL(MotorState::WheelTest, r.state());
  TEST_ASSERT_EQUAL(Wheels::Left, r.update(100 + kWheelTestMs - 1));
  TEST_ASSERT_EQUAL(Wheels::None, r.update(100 + kWheelTestMs));
  TEST_ASSERT_EQUAL(Wheels::None, r.update(101));  // the clock wrapped around: it does not start again
  TEST_ASSERT_TRUE(r.start_test(Wheels::Right, 9000));
  TEST_ASSERT_EQUAL(Wheels::Right, r.update(9001));
  r.stop_test();
  TEST_ASSERT_EQUAL(Wheels::None, r.update(9002));
  TEST_ASSERT_TRUE(r.start_test(Wheels::Both, 10000));
  r.driver(DriverRequest::Take);  // any press of the driver ends it
  TEST_ASSERT_EQUAL(Wheels::None, r.update(10001));
}

static void test_wheel_test_is_gone_once_qnx_speaks() {
  for (const Takeover t : {Takeover::Auto, Takeover::Stop, Takeover::Driver}) {
    MotorRule r;
    TEST_ASSERT_TRUE(r.start_test(Wheels::Both, 0));
    r.decision(says(t), 10);
    TEST_ASSERT_EQUAL(Wheels::None, r.update(10));  // ended in the middle
    TEST_ASSERT_FALSE(r.start_test(Wheels::Both, 20));
    TEST_ASSERT_FALSE(r.start_test(Wheels::Both, 60000));  // nor later, when QNX is silent
    TEST_ASSERT_EQUAL(Wheels::None, r.update(60000));
  }
}

static void test_speed_has_a_limit() {
  TEST_ASSERT_EQUAL_UINT8(0, limit_speed(-5));
  TEST_ASSERT_EQUAL_UINT8(kSpeedStartPct, limit_speed(kSpeedStartPct));
  TEST_ASSERT_EQUAL_UINT8(kSpeedMaxPct, limit_speed(100));
  TEST_ASSERT_EQUAL_UINT8(kSpeedMaxPct, limit_speed(1000));
}

static void test_announce_takeover() {
  TEST_ASSERT_EQUAL(Announce::Lost, announce_state(false, true, true, Takeover::Auto));
  TEST_ASSERT_EQUAL(Announce::Unsure, announce_state(false, false, true, Takeover::Auto));
  TEST_ASSERT_EQUAL(Announce::Unsure, announce_state(true, true, false, Takeover::Auto));
  TEST_ASSERT_EQUAL(Announce::Auto, announce_state(true, true, true, Takeover::Auto));
  TEST_ASSERT_EQUAL(Announce::Stop, announce_state(true, true, true, Takeover::Stop));
  TEST_ASSERT_EQUAL(Announce::Driver, announce_state(true, true, true, Takeover::Driver));
}

static void test_announce_debounce() {
  AnnounceDebounce d(300);
  Announce out = Announce::Unsure;
  TEST_ASSERT_FALSE(d.update(Announce::Block, 0, out));      // power-on baseline: silent
  TEST_ASSERT_FALSE(d.update(Announce::Charge, 100, out));   // new state starts its hold
  TEST_ASSERT_FALSE(d.update(Announce::Charge, 399, out));
  TEST_ASSERT_TRUE(d.update(Announce::Charge, 400, out));    // held 300 ms: announced once
  TEST_ASSERT_EQUAL(Announce::Charge, out);
  TEST_ASSERT_FALSE(d.update(Announce::Charge, 900, out));
  TEST_ASSERT_FALSE(d.update(Announce::Unsure, 1000, out));  // a short blip back and forth stays quiet
  TEST_ASSERT_FALSE(d.update(Announce::Charge, 1100, out));
  TEST_ASSERT_FALSE(d.update(Announce::Charge, 2000, out));
  TEST_ASSERT_FALSE(d.update(Announce::Lost, 3000, out));
  TEST_ASSERT_TRUE(d.update(Announce::Lost, 3300, out));
  TEST_ASSERT_EQUAL(Announce::Lost, out);
  TEST_ASSERT_EQUAL(Announce::Lost, d.current());
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_hello_roundtrip);
  RUN_TEST(test_frame_roundtrip_and_layout);
  RUN_TEST(test_extended_and_remote_flags);
  RUN_TEST(test_encode_rejects_bad_input);
  RUN_TEST(test_decode_rejects_bad_input);
  RUN_TEST(test_status_roundtrip);
  RUN_TEST(test_bms_status_pack);
  RUN_TEST(test_unpack_checks_id_and_dlc);
  RUN_TEST(test_request_and_ack_roundtrip);
  RUN_TEST(test_freshness);
  RUN_TEST(test_announce_state);
  RUN_TEST(test_car_status_layout);
  RUN_TEST(test_takeover_frames_refuse_bad_input);
  RUN_TEST(test_knobs);
  RUN_TEST(test_sensor_readings);
  RUN_TEST(test_typed_distances);
  RUN_TEST(test_sources);
  RUN_TEST(test_one_press_is_always_enough);
  RUN_TEST(test_give_back_does_not_stay);
  RUN_TEST(test_take_stays_until_qnx_says_driver);
  RUN_TEST(test_second_press_takes_the_car_again);
  RUN_TEST(test_a_press_qnx_could_not_obey_is_not_undone);
  RUN_TEST(test_lost_decisions_ask_for_the_driver);
  RUN_TEST(test_press_needs_to_hold);
  RUN_TEST(test_loose_button_counts_once);
  RUN_TEST(test_motors_start_stopped);
  RUN_TEST(test_motors_wait_for_the_driver_after_a_reset);
  RUN_TEST(test_motors_stop_when_qnx_says_so);
  RUN_TEST(test_motors_stop_on_silence);
  RUN_TEST(test_lost_decisions_need_the_driver);
  RUN_TEST(test_one_press_at_power_on);
  RUN_TEST(test_motors_need_a_living_sender);
  RUN_TEST(test_driver_stops_the_motors_at_once);
  RUN_TEST(test_silenced_car_does_not_move);
  RUN_TEST(test_wheel_test_ends_by_itself);
  RUN_TEST(test_wheel_test_is_gone_once_qnx_speaks);
  RUN_TEST(test_speed_has_a_limit);
  RUN_TEST(test_announce_takeover);
  RUN_TEST(test_announce_debounce);
  return UNITY_END();
}
