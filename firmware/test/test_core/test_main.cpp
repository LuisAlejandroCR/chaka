// test_main.cpp: host unit tests of lib/chaka_core (wire format, frames of both demos, bench inputs, motor rule, announced state, sounds, screen clips). Run: pio test -e native
#include <string.h>

#include <initializer_list>

#include <unity.h>

#include "announce.h"
#include "car_inputs.h"
#include "clip_pack.h"
#include "clip_player.h"
#include "demo_frames.h"
#include "chaka_wire.h"
#include "manual_tests.h"
#include "motor_rule.h"
#include "sounds.h"
#include "strip.h"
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

// With the CAN cable out, the box said UNSURE while QNX was saying DRIVER.
static void test_undelivered_auto_is_not_shown() {
  TakeoverDecision d;
  d.decision = Takeover::Driver;
  TEST_ASSERT_TRUE(shows_undelivered(d));
  d.decision = Takeover::Stop;
  TEST_ASSERT_TRUE(shows_undelivered(d));
  for (const Takeover moving : {Takeover::Auto, Takeover::TakeOver}) {
    d.decision = moving;
    TEST_ASSERT_FALSE(shows_undelivered(d));
  }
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
  f.data[1] = 10;
  TEST_ASSERT_FALSE(unpack(f, o));
  PilotStatus p;
  p.confidence_pct = 101;
  PilotStatus po;
  TEST_ASSERT_FALSE(unpack(pack(p), po));
  GuardDecision battery;
  TEST_ASSERT_FALSE(unpack(pack(d), battery));  // the two demos never read each other's decision
}

// The bytes of the hand-over. What a firmware from before it did with each frame: refuse it, so it hears nothing and stops.
static void test_the_bytes_of_the_warning() {
  const auto old_firmware_refuses = [](const CanFrame& f) { return f.dlc != 3 || f.data[0] > 2 || f.data[1] > 8; };
  TakeoverDecision d, o;
  d.decision = Takeover::TakeOver;
  d.reason = TakeoverReason::SensorMissing;
  d.counter = 9;
  d.seconds_left = 10;
  d.heard = 77;
  CanFrame f = pack(d);
  const uint8_t wire[5] = {3, 3, 9, 10, 77};  // the same bytes qnx/takeover_guard sends
  TEST_ASSERT_EQUAL_UINT8(5, f.dlc);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(wire, f.data, 5);
  TEST_ASSERT_TRUE(old_firmware_refuses(f));
  d.seconds_left = 6;
  d.raised = true;
  f = pack(d);
  TEST_ASSERT_EQUAL_HEX8(0x86, f.data[3]);
  TEST_ASSERT_TRUE(unpack(f, o));
  TEST_ASSERT_EQUAL(Takeover::TakeOver, o.decision);
  TEST_ASSERT_EQUAL(TakeoverReason::SensorMissing, o.reason);
  TEST_ASSERT_EQUAL_UINT8(6, o.seconds_left);
  TEST_ASSERT_EQUAL_UINT8(77, o.heard);
  TEST_ASSERT_TRUE(o.raised);
  TEST_ASSERT_FALSE(button_gives_back(o));
  f.data[3] = kRaised;  // a warning with no seconds left is over
  TEST_ASSERT_FALSE(unpack(f, o));
  f.data[3] = 6;
  for (f.dlc = 0; f.dlc <= 8; ++f.dlc) TEST_ASSERT_EQUAL(f.dlc == 5, unpack(f, o));  // no other length, the old ones neither
  for (const uint8_t no_cause : {0, 1, 7, 8, 9}) {
    f = pack(d);
    f.data[1] = no_cause;
    TEST_ASSERT_FALSE(unpack(f, o));
  }

  d = TakeoverDecision{};
  d.reason = TakeoverReason::NobodyTook;
  f = pack(d);
  TEST_ASSERT_TRUE(old_firmware_refuses(f));
  TEST_ASSERT_TRUE(unpack(f, o) && !button_gives_back(o));  // the first press only answers
  d.still_wrong = TakeoverReason::LowConfidence;  // the fault is still there: a press gives nothing back
  f = pack(d);
  TEST_ASSERT_EQUAL_UINT8(6, f.data[3]);
  TEST_ASSERT_TRUE(old_firmware_refuses(f));
  TEST_ASSERT_TRUE(unpack(f, o) && !button_gives_back(o));
  TEST_ASSERT_EQUAL(TakeoverReason::LowConfidence, o.still_wrong);
  d.reason = TakeoverReason::DriverTook;
  TEST_ASSERT_FALSE(button_gives_back(d));
  TEST_ASSERT_TRUE(unpack(pack(d), o) && o.still_wrong == TakeoverReason::LowConfidence);
  f.data[3] = 7;  // an obstacle is not a fault
  TEST_ASSERT_FALSE(unpack(f, o));
  for (const uint8_t only_driver : {1, 2}) {  // AUTO and STOP have nothing to add
    f = pack(d);
    f.data[0] = only_driver;
    TEST_ASSERT_FALSE(unpack(f, o));
  }
  for (const Takeover t : {Takeover::Driver, Takeover::Auto, Takeover::Stop}) {  // with nothing to add, the fourth is 0
    d = TakeoverDecision{};
    d.decision = t;
    d.reason = TakeoverReason::DriverTook;
    f = pack(d);
    TEST_ASSERT_EQUAL_UINT8(0, f.data[3]);
    TEST_ASSERT_TRUE(unpack(f, o) && o.decision == t);
    TEST_ASSERT_TRUE(old_firmware_refuses(f));
    TEST_ASSERT_EQUAL(t == Takeover::Driver, button_gives_back(d));
  }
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

void test_an_echo_is_timed_by_its_edges() {
  EchoPulse echo;
  const auto mm = [&] { return ultrasonic_distance(echo.started(), echo.ended(), echo.lasted_us()); };
  for (const uint32_t rose : {1000u, 4294967000u}) {  // also while the clock of microseconds wraps around
    echo.start();
    TEST_ASSERT_FALSE(mm().valid);
    echo.edge(rose);
    TEST_ASSERT_TRUE(echo.started() && !echo.ended());
    TEST_ASSERT_EQUAL_UINT16(kFarMm, mm().mm);  // the task gave up waiting: no echo in range
    echo.edge(rose + 1167);
    echo.edge(rose + 9000), echo.edge(rose + 9100);  // whatever comes later does not change it
    TEST_ASSERT_EQUAL_UINT16(200, mm().mm);
  }
  echo.start();  // a spike of the motors before the echo is not an echo
  echo.edge(500), echo.edge(503);
  TEST_ASSERT_FALSE(echo.started());
  echo.edge(900), echo.edge(900 + 1167);
  TEST_ASSERT_EQUAL_UINT16(200, mm().mm);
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

// QNX has to know whether a person asked: the car alone never answers a warning.
static void test_a_press_is_told_from_a_loss() {
  DriverRequests r;
  r.now(false, false, 0);
  TEST_ASSERT_FALSE(r.by_itself());
  r.now(false, true, 100);
  TEST_ASSERT_TRUE(r.by_itself());
  r.now(false, false, 200);                   // the loss is over, and QNX has not said DRIVER yet
  TEST_ASSERT_TRUE(r.by_itself());
  r.press(false, false, 300);                 // and now somebody is there
  TEST_ASSERT_EQUAL(DriverRequest::Take, r.now(false, true, 300));
  TEST_ASSERT_FALSE(r.by_itself());
  TEST_ASSERT_EQUAL(DriverRequest::None, r.now(true, false, 5000));
  r.now(false, true, 6000);                   // a later loss is not that person any more
  TEST_ASSERT_TRUE(r.by_itself());
  TEST_ASSERT_EQUAL(DriverRequest::None, r.now(true, false, 7000));
  TEST_ASSERT_FALSE(r.by_itself());
  r.press(false, false, 8000);                // a press, and the loss in the middle of it
  r.now(false, true, 8100);
  TEST_ASSERT_FALSE(r.by_itself());

  DriverRequests hand;  // on the phone: a person, also when the car was already asking by itself
  hand.now(false, true, 1000);
  TEST_ASSERT_TRUE(hand.by_itself());
  TEST_ASSERT_TRUE(hand.take(1100));
  TEST_ASSERT_FALSE(hand.take(1200));
  TEST_ASSERT_EQUAL(DriverRequest::Take, hand.now(false, true, 1300));
  TEST_ASSERT_FALSE(hand.by_itself());
}

// A sensor that got stuck goes on showing its last reading: "nothing near", for ever.
static void test_an_old_reading_is_a_missing_sensor() {
  const Distance d = typed_distance(900);
  for (const uint32_t at : {0u, 5000u, 0xFFFFFF80u}) {  // the clock wraps around in the last one
    TEST_ASSERT_TRUE(still_valid(d, at, at).valid);
    TEST_ASSERT_EQUAL_UINT16(900, still_valid(d, at, at + 299).mm);
    TEST_ASSERT_TRUE(still_valid(d, at, at - 2).valid);  // stored a moment after the clock was read
    for (const uint32_t age : {300u, 301u, 1000u, 30000u, 600000u}) TEST_ASSERT_FALSE(still_valid(d, at, at + age).valid);
  }
  TEST_ASSERT_FALSE(still_valid(Distance{}, 5000, 5000).valid);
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

// What QNX would send next: each decision with a new counter. heard: the last CarStatus it knew of.
static TakeoverDecision says(Takeover t, uint8_t heard = 0) {
  static uint8_t counter = 0;
  TakeoverDecision d;
  d.decision = t;
  d.counter = ++counter;
  d.heard = heard;
  return d;
}

static Distance at(int mm) { return typed_distance(mm); }  // negative: that sensor does not answer
constexpr int kClear = 900, kClose = kObstacleMm - 1, kMissing = -1;

static void stands(MotorRule& r, uint32_t now) {
  TEST_ASSERT_FALSE(r.update(now).any());
}
static void runs(MotorRule& r, uint32_t now) {
  const Speeds s = r.update(now);
  TEST_ASSERT_EQUAL_UINT8(kSpeedStartPct, s.left);
  TEST_ASSERT_EQUAL_UINT8(kSpeedStartPct, s.right);
  TEST_ASSERT_EQUAL(MotorState::Running, r.state());
}
// The board calls update() in every loop: without it for kLoopLostMs, the wheels stopped by themselves.
static void loops(MotorRule& r, uint32_t from, uint32_t to) {
  for (uint32_t t = from; t < to; t += 10) r.update(t);
}
// From now on the car slows down in a straight line, and stands still at the end.
static void slows_down(MotorRule& r, uint32_t now) {
  uint8_t before = kSpeedStartPct;
  for (uint32_t t = 0; t < kSlowDownMs; t += 10) {
    const Speeds s = r.update(now + t);
    TEST_ASSERT_EQUAL(MotorState::SlowingDown, r.state());
    TEST_ASSERT_UINT8_WITHIN(1, kSpeedStartPct - kSpeedStartPct * t / kSlowDownMs, s.left);
    TEST_ASSERT_TRUE(s.left <= before && s.left == s.right);
    TEST_ASSERT_TRUE(r.hazard());
    before = s.left;
  }
  for (uint32_t t = 0; t < 20000; t += 50) stands(r, now + kSlowDownMs + t);
}

static MotorRule new_car() {
  MotorRule r;
  r.sees(at(kClear), at(kClear));
  return r;
}

// A car that is moving at time 1000: QNX said AUTO and the driver handed it over.
static MotorRule moving_car() {
  MotorRule r = new_car();
  r.driver(DriverRequest::GiveBack);
  r.decision(says(Takeover::Auto), 1000);
  runs(r, 1000);
  TEST_ASSERT_FALSE(r.hazard());
  return r;
}

static void test_motors_start_stopped() {
  MotorRule r = new_car();
  TEST_ASSERT_EQUAL(MotorState::NoFreshDecision, r.state());
  stands(r, 0);
  stands(r, 5000);
  r.driver(DriverRequest::GiveBack);  // the driver alone moves nothing
  stands(r, 5001);
  TEST_ASSERT_EQUAL(MotorState::NoFreshDecision, r.state());
  MotorRule blind;  // and nothing moves a car that has not looked at its own sensors yet
  blind.driver(DriverRequest::GiveBack);
  blind.decision(says(Takeover::Auto), 0);
  stands(blind, 0);
}

static void test_motors_wait_for_the_driver_after_a_reset() {
  for (const Takeover t : {Takeover::Auto, Takeover::TakeOver}) {  // a board that just started in the middle of either
    MotorRule r = new_car();
    for (uint32_t now = 0; now < 5000; now += 200) {
      r.decision(says(t), now);
      stands(r, now);
      TEST_ASSERT_EQUAL(MotorState::WaitsForDriver, r.state());
      TEST_ASSERT_FALSE(r.hazard());
    }
    r.driver(DriverRequest::GiveBack);
    r.decision(says(Takeover::Auto), 5000);
    runs(r, 5000);
  }
}

// Row 1: STOP cuts, and the car goes on by itself.
static void test_stop_cuts_the_motors() {
  MotorRule r = moving_car();
  r.decision(says(Takeover::Stop), 1200);
  stands(r, 1200);
  TEST_ASSERT_EQUAL(MotorState::NotAuto, r.state());
  TEST_ASSERT_FALSE(r.hazard());
  r.decision(says(Takeover::Auto), 1400);  // the way is clear again
  runs(r, 1400);
}

// Rows 2, 4 and 5: the car goes on while QNX warns, however long, and slows down when it says DRIVER.
static void test_the_car_drives_while_qnx_warns() {
  for (const bool answered : {true, false}) {
    MotorRule r = moving_car();
    uint32_t now = 1200;
    for (; now < 11200; now += 10) {
      if (now % 200 == 0) r.decision(says(Takeover::TakeOver), now);
      r.sees(at(kClear), at(kMissing));  // one sensor is enough to go on
      runs(r, now);
      TEST_ASSERT_TRUE(r.hazard());
    }
    if (answered) r.driver(DriverRequest::Take);  // the button counts at once: that TAKEOVER is from before it
    r.decision(says(answered ? Takeover::TakeOver : Takeover::Driver), now);
    MotorRule waiting = r;
    for (uint32_t t = 0; t < 20000; t += 100) {
      if (t % 200 == 0 && t > 0) waiting.decision(says(Takeover::Driver), now + t);
      const Speeds s = waiting.update(now + t);
      TEST_ASSERT_EQUAL(t < kSlowDownMs, s.any());
      TEST_ASSERT_EQUAL(t < kSlowDownMs || !answered, waiting.hazard());  // it blinks until somebody answers
    }
    waiting.driver(DriverRequest::Take);
    waiting.update(now + 20000);
    TEST_ASSERT_FALSE(waiting.hazard());
    slows_down(r, now);
  }
}

// Row 5, if QNX never ends its warning: the board does, gently, and the next TAKEOVER or AUTO does not start it again.
static void test_the_board_ends_a_warning_that_never_ends() {
  MotorRule r = moving_car();
  uint32_t now = 1000;
  for (int warning = 0; warning < 2; ++warning) {
    const uint32_t since = now + 200;
    for (uint32_t t = since; t < since + 30000; t += 10) {
      const uint32_t warned_ms = t - since;
      const bool gap = warned_ms % 3000 >= 2800;  // a decision lost now and then does not start the count again
      if (t % 200 == 0 && !gap) r.decision(says(warned_ms > 20000 && warned_ms % 400 ? Takeover::Auto : Takeover::TakeOver), t);
      const Speeds s = r.update(t);
      TEST_ASSERT_EQUAL(warned_ms < kWarningMaxMs, r.state() == MotorState::Running);
      TEST_ASSERT_EQUAL(warned_ms < kWarningMaxMs + kSlowDownMs, s.any());
      if (warned_ms == kWarningMaxMs + 750) TEST_ASSERT_UINT8_WITHIN(1, kSpeedStartPct / 2, s.left);
      TEST_ASSERT_TRUE(r.hazard());
      now = t;
    }
    r.driver(DriverRequest::Take);
    r.driver(DriverRequest::GiveBack);
    r.decision(says(Takeover::Auto), now);
    runs(r, now);
    now -= now % 200;
  }
}

// Row 1 and row 8: the car's own sensors cut, without waiting for QNX, whatever it says.
static void test_an_obstacle_cuts_at_once() {
  const int seen[][2] = {{kClose, kClear}, {kClear, kClose}, {kClose, kMissing}, {kMissing, kClose}, {0, 0}};
  for (const auto& s : seen) {
    MotorRule r = moving_car();
    TEST_ASSERT_TRUE(r.sees(at(s[0]), at(s[1])));   // QNX has to hear it now
    TEST_ASSERT_FALSE(r.sees(at(s[0]), at(s[1])));  // and once
    stands(r, 1001);
    TEST_ASSERT_EQUAL(MotorState::Obstacle, r.state());
    TEST_ASSERT_TRUE(r.tells_obstacle(50));
    r.decision(says(Takeover::Auto, 49), 1100);  // sent before QNX knew
    stands(r, 1100);
    r.sees(at(kClear), at(kClear));
    stands(r, 1101);
    r.decision(says(Takeover::Stop, 50), 1150);
    TEST_ASSERT_FALSE(r.tells_obstacle(51));
    r.decision(says(Takeover::Auto, 51), 1200);  // no fault: it goes on by itself
    if (s[0] == kMissing || s[1] == kMissing) {  // but it stopped with one sensor: that forgot the hand-over, and a press is needed
      stands(r, 1200);
      TEST_ASSERT_FALSE(r.has_the_car());
      r.driver(DriverRequest::GiveBack);
      r.decision(says(Takeover::Auto, 51), 1250);
    }
    runs(r, 1250);

    r.decision(says(Takeover::TakeOver), 1300);
    runs(r, 1300);
    r.sees(at(s[0]), at(s[1]));
    stands(r, 1301);
    TEST_ASSERT_TRUE(r.tells_obstacle(60));
    r.sees(at(kClear), at(kClear));
    for (uint32_t now = 1400; now < 12000; now += 100) {  // the warning does not move the car again, also if QNX knew
      r.decision(says(now < 11300 ? Takeover::TakeOver : Takeover::Driver, now < 6000 ? 59 : 60), now);
      stands(r, now);
      TEST_ASSERT_TRUE(r.hazard());
    }
  }
  MotorRule r = moving_car();
  r.sees(at(kObstacleMm), at(kMissing));  // exactly at the limit is not closer than the limit
  runs(r, 1001);
  r.sees(Distance{0, false}, at(kClear));  // a sensor that does not answer sees nothing
  runs(r, 1002);
}

// How old a decision is: it carries the counter of the last CarStatus that QNX had heard. After an obstacle, only one that
// heard a frame that told it counts, however long the others were on their way.
static void test_only_a_decision_that_knows_the_obstacle_moves_the_car() {
  for (const uint8_t first : {0, 100, 250}) {  // the counter wraps around in the last one
    MotorRule twice = moving_car();  // the second one comes before QNX answered for the first
    for (const uint8_t frame : {first, static_cast<uint8_t>(first + 1)}) {
      twice.sees(at(kClose), at(kClose));
      twice.sees(at(kClear), at(kClear));
      TEST_ASSERT_TRUE(twice.tells_obstacle(frame));
    }
    twice.decision(says(Takeover::Stop, first), 1001);
    twice.decision(says(Takeover::Auto, first), 1002);
    stands(twice, 1002);
    TEST_ASSERT_TRUE(twice.tells_obstacle(static_cast<uint8_t>(first + 2)));
    MotorRule r = moving_car();
    TEST_ASSERT_FALSE(r.tells_obstacle(static_cast<uint8_t>(first - 1)));
    r.sees(at(kClose), at(kClose));
    TEST_ASSERT_TRUE(r.tells_obstacle(first));
    r.sees(at(kClear), at(kClear));
    for (int i = 1; i < 10; ++i) TEST_ASSERT_TRUE(r.tells_obstacle(static_cast<uint8_t>(first + i)));  // until it is answered
    const uint32_t now = 1010;
    for (int age = -100; age <= 20; ++age) {
      if (age == 10) continue;  // the frame that asks below
      const uint8_t heard = static_cast<uint8_t>(first + age);
      const bool knows = age >= 0 && age < 10;  // later ones were never sent
      for (const Takeover before : {Takeover::Stop, Takeover::Driver, Takeover::Auto}) {
        r.decision(says(Takeover::Auto, static_cast<uint8_t>(first - 1)), now);  // these go on arriving meanwhile
        stands(r, now);
        MotorRule one = r;
        one.decision(says(before, heard), now);
        TEST_ASSERT_EQUAL(!knows, one.tells_obstacle(static_cast<uint8_t>(first + 10)));
        one.decision(says(Takeover::Auto, heard), now + 1);
        TEST_ASSERT_EQUAL(knows, one.update(now + 2).any());
        if (!knows) continue;
        one.sees(at(kClear), at(kClose));  // and another one: what QNX knew was about the first
        one.sees(at(kClear), at(kClear));
        TEST_ASSERT_TRUE(one.tells_obstacle(static_cast<uint8_t>(first + 11)));
        one.decision(says(Takeover::Stop, static_cast<uint8_t>(first + 10)), now + 3);
        one.decision(says(Takeover::Auto, static_cast<uint8_t>(first + 10)), now + 4);
        stands(one, now + 5);
        one.decision(says(Takeover::Auto, static_cast<uint8_t>(first + 11)), now + 6);
        runs(one, now + 7);
      }
    }
  }
}

// Row 7: nobody on the line, or nobody watching. The board slows down by itself, and an obstacle still cuts.
static void test_the_board_stops_by_itself() {
  MotorRule lost = moving_car();
  loops(lost, 1000, 1000 + kMotorDecisionMs);
  runs(lost, 1000 + kMotorDecisionMs - 1);
  MotorRule also = lost;
  slows_down(lost, 1000 + kMotorDecisionMs);
  TEST_ASSERT_TRUE(lost.hazard());
  loops(also, 1000 + kMotorDecisionMs, 2301);
  TEST_ASSERT_EQUAL(MotorState::SlowingDown, also.state());
  also.sees(at(kClear), at(kClose));
  stands(also, 2301);
  also.sees(at(kClear), at(kClear));  // the obstacle is gone, and the rest of the gentle stop with it
  for (uint32_t t = 2302; t < 6000; t += 10) stands(also, t);

  for (const Takeover t : {Takeover::Auto, Takeover::TakeOver}) {
    MotorRule blind = moving_car();
    blind.decision(says(t), 1100);
    TEST_ASSERT_TRUE(blind.sees(at(kMissing), at(kMissing)));
    MotorRule sees_again = blind;
    slows_down(blind, 1101);
    sees_again.update(1101);
    sees_again.sees(at(kClear), at(kClear));  // QNX missed it and goes on: the car still needs a person
    for (uint32_t now = 1200; now < 9000; now += 100) {
      sees_again.decision(says(t), now);
      TEST_ASSERT_EQUAL(now < 1101 + kSlowDownMs, sees_again.update(now).any());
    }
    TEST_ASSERT_EQUAL(MotorState::WaitsForDriver, sees_again.state());
    TEST_ASSERT_TRUE(sees_again.hazard());
  }
}

// A DRIVER that overtook a warning, or an AUTO: the late one does not move the car again.
static void test_a_late_frame_moves_nothing() {
  for (const Takeover t : {Takeover::Auto, Takeover::TakeOver}) {
    MotorRule r = moving_car();
    const TakeoverDecision late = says(t);
    r.decision(says(Takeover::Driver), 1200);
    r.update(1200);
    r.decision(late, 1210);
    loops(r, 1210, 1500);
    const Speeds s = r.update(1500);
    TEST_ASSERT_EQUAL(MotorState::SlowingDown, r.state());
    TEST_ASSERT_TRUE(s.left < kSpeedStartPct);
  }
}

// Nor does it when a STOP or a DRIVER as late as that comes first.
static void test_a_late_stop_does_not_make_a_late_auto_new() {
  for (const Takeover t : {Takeover::Stop, Takeover::Driver}) {
    MotorRule r = moving_car();
    const TakeoverDecision late = says(t, 10), late_auto = says(Takeover::Auto, 15);
    r.decision(says(Takeover::Stop, 20), 1200);
    r.decision(late, 1210);
    r.decision(late_auto, 1220);
    stands(r, 1220);
    r.decision(says(Takeover::Auto, 25), 1400);  // and a new one still does
    runs(r, 1400);
  }
}

// A guard that starts again counts from zero, and it may be back before anybody misses it. It says DRIVER first.
static void test_a_guard_that_starts_again_is_heard() {
  for (const uint8_t behind : {1, 90, 127, 128, 200}) {
    MotorRule r = new_car();
    TakeoverDecision d = says(Takeover::Auto, 30);
    r.driver(DriverRequest::GiveBack);
    r.decision(d, 1000);
    runs(r, 1000);
    d.counter = static_cast<uint8_t>(d.counter - behind);
    d.heard = 33;
    d.decision = Takeover::Driver;
    r.decision(d, 1200);
    MotorRule waits = r;
    waits.decision(says(Takeover::Auto, 31), 1210);  // of the guard before: it had not left yet
    waits.update(1210);
    TEST_ASSERT_NOT_EQUAL(MotorState::Running, waits.state());
    r.driver(DriverRequest::GiveBack);
    ++d.counter;
    d.decision = Takeover::Auto;
    r.decision(d, 1400);
    runs(r, 1400);
  }
}

static void test_each_side_keeps_its_speed() {
  MotorRule r = moving_car();
  r.set_speed(60, 100);
  TEST_ASSERT_EQUAL_UINT8(kSpeedMaxPct, r.speed().right);
  r.update(1001);
  r.driver(DriverRequest::Take);
  loops(r, 1100, 1100 + kSlowDownMs / 2);
  const Speeds s = r.update(1100 + kSlowDownMs / 2);
  TEST_ASSERT_EQUAL_UINT8(30, s.left);
  TEST_ASSERT_EQUAL_UINT8(40, s.right);
}

static void test_motors_stop_on_silence() {
  MotorRule r = moving_car();
  loops(r, 1000, 1000 + kMotorDecisionMs);
  slows_down(r, 1000 + kMotorDecisionMs);
  TEST_ASSERT_EQUAL(MotorState::NoFreshDecision, r.state());
  stands(r, 1000);  // the clock wrapped around: the old AUTO does not come back
}

// A loop() that comes back late finds the wheels stopped by the timer of motors.cpp: there is nothing left to slow down.
static void test_a_loop_that_was_held_up_starts_no_gentle_stop() {
  for (const uint32_t held_ms : {100, 200, 201, 599, 600, 1000, 1499, 5000}) {  // after the last decision, at 1000
    for (const bool told : {false, true}) {  // QNX said DRIVER, and the frame was waiting when the loop came back
      MotorRule r = moving_car();
      if (told) r.decision(says(Takeover::Driver), 1000 + held_ms);
      const uint8_t first = r.update(1000 + held_ms).left;
      if (!told && held_ms < kMotorDecisionMs) {
        TEST_ASSERT_EQUAL(MotorState::Running, r.state());  // the last AUTO still counts
        continue;
      }
      TEST_ASSERT_EQUAL_UINT8(held_ms > kLoopLostMs ? 0 : kSpeedStartPct, first);
      for (uint32_t t = 1; t < 3000 && held_ms > kLoopLostMs; ++t) stands(r, 1000 + held_ms + t);
    }
  }
}

// The decisions stop and come back while QNX goes on saying AUTO, because it still hears the car.
static void test_lost_decisions_need_the_driver() {
  for (const bool noticed : {true, false}) {  // false: the late decision comes before anybody looked at the clock
    MotorRule r = moving_car();
    TEST_ASSERT_FALSE(r.decisions_lost());
    loops(r, 1000, 1000 + kMotorDecisionMs);
    if (noticed) {
      r.update(1000 + kMotorDecisionMs);
      TEST_ASSERT_TRUE(r.decisions_lost());
    }
    for (uint32_t t = 1000 + kMotorDecisionMs; t < 5000; t += 200) {
      r.decision(says(t % 400 ? Takeover::Auto : Takeover::TakeOver), t);
      TEST_ASSERT_EQUAL(t < 1000 + kMotorDecisionMs + kSlowDownMs, r.update(t).any());
      TEST_ASSERT_NOT_EQUAL(MotorState::Running, r.state());  // an AUTO from before QNX knew: not believed
      TEST_ASSERT_TRUE(r.decisions_lost());
    }
    TEST_ASSERT_EQUAL(MotorState::NoFreshDecision, r.state());
    r.decision(says(Takeover::Stop), 5000);
    stands(r, 5000);
    TEST_ASSERT_TRUE(r.decisions_lost());
    r.decision(says(Takeover::Driver), 5200);  // now it knows
    TEST_ASSERT_FALSE(r.decisions_lost());
    r.decision(says(Takeover::Auto), 5400);
    stands(r, 5400);
    TEST_ASSERT_EQUAL(MotorState::WaitsForDriver, r.state());
    r.driver(DriverRequest::GiveBack);
    r.decision(says(Takeover::Auto), 5600);
    runs(r, 5600);
  }
}

static void test_one_press_at_power_on() {
  MotorRule r = new_car();
  stands(r, 60000);  // QNX takes its time to start: that is not a loss
  TEST_ASSERT_FALSE(r.decisions_lost());
  r.driver(DriverRequest::GiveBack);
  stands(r, 90000);
  r.decision(says(Takeover::Auto), 90000);
  runs(r, 90000);
}

static void test_motors_need_a_living_sender() {
  MotorRule r = moving_car();
  TakeoverDecision stuck = says(Takeover::Auto);
  r.decision(stuck, 1200);
  loops(r, 1000, 1200);
  for (uint32_t t = 1200; t < 1200 + kMotorDecisionMs; t += 100) r.decision(stuck, t), r.update(t);
  r.update(1200 + kMotorDecisionMs);  // same counter: not a sign of life
  TEST_ASSERT_EQUAL(MotorState::SlowingDown, r.state());
  r = moving_car();
  stuck = says(Takeover::Auto);
  r.decision(stuck, 1200);
  stuck.decision = Takeover::Stop;  // a STOP counts even with a repeated counter
  r.decision(stuck, 1250);
  stands(r, 1250);
  stuck.decision = Takeover::Auto;  // and the repeated AUTO after it does not move the car again
  r.decision(stuck, 1300);
  stands(r, 1300);
}

static void test_the_button_counts_without_qnx() {
  MotorRule r = moving_car();
  r.driver(DriverRequest::Take);
  r.update(1001);
  TEST_ASSERT_EQUAL(MotorState::SlowingDown, r.state());
  r.decision(says(Takeover::Auto), 1010);  // sent before QNX knew about the press
  slows_down(r, 1001);
  TEST_ASSERT_FALSE(r.hazard());  // the driver is there
  r = moving_car();
  r.driver(DriverRequest::Take);
  r.driver(DriverRequest::GiveBack);
  r.update(1002);
  TEST_ASSERT_EQUAL(MotorState::SlowingDown, r.state());  // it takes a new AUTO
  r.decision(says(Takeover::Auto), 1200);
  runs(r, 1200);
}

static void test_silenced_car_does_not_move() {
  MotorRule r = moving_car();
  r.silence(true);
  r.decision(says(Takeover::Auto), 1100);
  slows_down(r, 1100);
  TEST_ASSERT_EQUAL(MotorState::Silenced, r.state());
  TEST_ASSERT_FALSE(MotorRule(r).start_test(Wheels::Both, 1100));
  r = moving_car();
  r.silence(true);
  r.silence(false);
  r.update(1101);
  TEST_ASSERT_EQUAL(MotorState::SlowingDown, r.state());
  r.decision(says(Takeover::Auto), 1300);
  runs(r, 1300);
}

static Wheels turns(MotorRule& r, uint32_t now) {
  const Speeds s = r.update(now);
  return static_cast<Wheels>((s.left ? 1 : 0) | (s.right ? 2 : 0));
}

static void test_wheel_test_ends_by_itself() {
  MotorRule r;
  TEST_ASSERT_TRUE(r.start_test(Wheels::Left, 100));
  TEST_ASSERT_EQUAL(Wheels::Left, turns(r, 100));
  TEST_ASSERT_EQUAL(MotorState::WheelTest, r.state());
  TEST_ASSERT_EQUAL(Wheels::Left, turns(r, 100 + kWheelTestMs - 1));
  TEST_ASSERT_EQUAL(Wheels::None, turns(r, 100 + kWheelTestMs));
  TEST_ASSERT_EQUAL(Wheels::None, turns(r, 101));  // the clock wrapped around: it does not start again
  TEST_ASSERT_TRUE(r.start_test(Wheels::Right, 9000));
  TEST_ASSERT_EQUAL(Wheels::Right, turns(r, 9001));
  r.stop_test();
  TEST_ASSERT_EQUAL(Wheels::None, turns(r, 9002));
  TEST_ASSERT_TRUE(r.start_test(Wheels::Both, 10000));
  TEST_ASSERT_EQUAL(Wheels::Both, turns(r, 10000));
  r.driver(DriverRequest::Take);  // any press of the driver ends it
  TEST_ASSERT_EQUAL(Wheels::None, turns(r, 10001));
}

static void test_wheel_test_is_gone_once_qnx_speaks() {
  for (const Takeover t : {Takeover::Auto, Takeover::Stop, Takeover::Driver, Takeover::TakeOver}) {
    MotorRule r = new_car();
    TEST_ASSERT_TRUE(r.start_test(Wheels::Both, 0));
    r.decision(says(t), 10);
    stands(r, 10);  // ended in the middle
    TEST_ASSERT_FALSE(r.start_test(Wheels::Both, 20));
    TEST_ASSERT_FALSE(r.start_test(Wheels::Both, 60000));  // nor later, when QNX is silent
    stands(r, 60000);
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
  TEST_ASSERT_EQUAL(Announce::TakeOver, announce_state(true, true, true, Takeover::TakeOver));
  TEST_ASSERT_EQUAL(Announce::Unsure, announce_state(true, true, false, Takeover::TakeOver));
}

// tools/host/rehearse.py reads these words on the serial port of the box.
static void test_the_names_of_the_states() {
  TEST_ASSERT_EQUAL_STRING("UNSURE", announce_name(Announce::Unsure));
  TEST_ASSERT_EQUAL_STRING("QNX LOST", announce_name(Announce::Lost));
  TEST_ASSERT_EQUAL_STRING("AUTO", announce_name(Announce::Auto));
  TEST_ASSERT_EQUAL_STRING("STOP", announce_name(Announce::Stop));
  TEST_ASSERT_EQUAL_STRING("DRIVER", announce_name(Announce::Driver));
  TEST_ASSERT_EQUAL_STRING("TAKE OVER", announce_name(Announce::TakeOver));
}

// The box says what its screen says. At power-on the person is at the wheel; once QNX has decided, losing the link and losing the
// decision are one word, UNSURE.
static void test_the_voice_says_what_the_screen_says() {
  for (Announce a : {Announce::Unsure, Announce::Lost}) {
    TEST_ASSERT_EQUAL(Announce::Driver, spoken(a, false));
    TEST_ASSERT_EQUAL(Announce::Unsure, spoken(a, true));
  }
  for (Announce a : {Announce::Auto, Announce::Stop, Announce::Driver, Announce::TakeOver}) {
    TEST_ASSERT_EQUAL(a, spoken(a, false));
    TEST_ASSERT_EQUAL(a, spoken(a, true));
  }
}

static void test_announce_debounce() {
  AnnounceDebounce d(300);
  Announce out = Announce::Unsure;
  TEST_ASSERT_FALSE(d.update(Announce::Stop, 0, out));     // power-on baseline: silent
  TEST_ASSERT_FALSE(d.update(Announce::Auto, 100, out));   // new state starts its hold
  TEST_ASSERT_FALSE(d.update(Announce::Auto, 399, out));
  TEST_ASSERT_TRUE(d.update(Announce::Auto, 400, out));    // held 300 ms: announced once
  TEST_ASSERT_EQUAL(Announce::Auto, out);
  TEST_ASSERT_FALSE(d.update(Announce::Auto, 900, out));
  TEST_ASSERT_FALSE(d.update(Announce::Unsure, 1000, out));  // a short blip back and forth stays quiet
  TEST_ASSERT_FALSE(d.update(Announce::Auto, 1100, out));
  TEST_ASSERT_FALSE(d.update(Announce::Auto, 2000, out));
  TEST_ASSERT_FALSE(d.update(Announce::Lost, 3000, out));
  TEST_ASSERT_TRUE(d.update(Announce::Lost, 3300, out));
  TEST_ASSERT_EQUAL(Announce::Lost, out);
  TEST_ASSERT_EQUAL(Announce::Lost, d.current());
}

// ---- The tone that repeats until a person answers.

using chaka::Alarm;
using chaka::AlarmBeat;
using chaka::AlarmRule;

// The box as loop() runs it: one look every 100 ms, and a speaker that plays what is due.
struct AlarmBox {
  AlarmRule rule;
  AlarmBeat beat;
  uint32_t ms = 0;
  int tones = 0;
  uint32_t last_tone_ms = 0;
  void look(Announce a, TakeoverReason why = TakeoverReason::None, bool raised = false) {
    TakeoverDecision d;
    d.reason = why;
    d.raised = raised;
    if (beat.due(rule.update(a, d, ms), ms)) ++tones, last_tone_ms = ms;
    ms += 100;
  }
  void car(DriverRequest r, uint8_t flags = 0) {
    chaka::CarStatus c;
    c.driver = r;
    c.flags = flags;
    rule.car_says(c, ms);
  }
  // How many tones sound in that time.
  int run(uint32_t for_ms, Announce a, TakeoverReason why = TakeoverReason::None, bool raised = false) {
    const int before = tones;
    for (uint32_t t = 0; t < for_ms; t += 100) look(a, why, raised);
    return tones - before;
  }
  // Someone gave the car to the autopilot and all was fine for a while.
  void drive() {
    run(1000, Announce::Driver, TakeoverReason::DriverTook);
    run(2000, Announce::Auto, TakeoverReason::PathClear);
  }
};

static void test_the_warning_sounds_until_it_ends() {
  AlarmBox b;
  b.drive();
  TEST_ASSERT_EQUAL(0, b.tones);
  b.look(Announce::TakeOver, TakeoverReason::SensorMissing);
  TEST_ASSERT_EQUAL(1, b.tones);                                                            // at the first frame, with no hold
  TEST_ASSERT_EQUAL(1, b.run(3900, Announce::TakeOver, TakeoverReason::SensorMissing));     // about every two seconds
  const uint32_t raised_ms = b.ms;
  b.look(Announce::TakeOver, TakeoverReason::SensorMissing, true);
  TEST_ASSERT_EQUAL(raised_ms, b.last_tone_ms);                                             // harder, at once
  TEST_ASSERT_EQUAL(Alarm::Harder, b.rule.level());
  TEST_ASSERT_EQUAL(6, b.run(6400, Announce::TakeOver, TakeoverReason::SensorMissing, true));  // and every second
  b.look(Announce::Driver, TakeoverReason::DriverTook);
  TEST_ASSERT_EQUAL(Alarm::Quiet, b.rule.level());                                          // the frames say it: at once
  TEST_ASSERT_EQUAL(0, b.run(20000, Announce::Driver, TakeoverReason::DriverTook));
}

static void test_it_insists_until_a_person_answers() {
  AlarmBox b;
  b.drive();
  b.run(10500, Announce::TakeOver, TakeoverReason::PilotSilent, true);
  TEST_ASSERT_EQUAL(10, b.run(30000, Announce::Driver, TakeoverReason::NobodyTook));        // every three seconds, with no end
  b.look(Announce::Driver, TakeoverReason::DriverTook);                                     // the first press, told by the frames
  TEST_ASSERT_EQUAL(Alarm::Quiet, b.rule.level());
  TEST_ASSERT_EQUAL(0, b.run(20000, Announce::Driver, TakeoverReason::DriverTook));
  // The button of the box answers too, and the same frame after it does not start it again.
  b.drive();
  b.run(500, Announce::TakeOver, TakeoverReason::PilotSilent);
  b.run(4000, Announce::Driver, TakeoverReason::NobodyTook);
  b.rule.pressed();
  TEST_ASSERT_EQUAL(0, b.run(20000, Announce::Driver, TakeoverReason::NobodyTook));
  // A box that was reset finds that nobody answered yet.
  AlarmBox fresh;
  TEST_ASSERT_EQUAL(3, fresh.run(9000, Announce::Driver, TakeoverReason::NobodyTook));
}

// Failures without a warning: no link, no car on the bus, no sensor. Nobody has the car, so it insists.
static void test_a_severe_failure_insists() {
  const struct { Announce a; TakeoverReason why; } ends[] = {{Announce::Lost, TakeoverReason::None}, {Announce::Unsure, TakeoverReason::None},
      {Announce::Driver, TakeoverReason::CarSilent}, {Announce::Driver, TakeoverReason::SensorMissing}};
  for (const auto& e : ends) {
    AlarmBox b;
    b.run(5000, e.a, e.why);
    TEST_ASSERT_EQUAL(0, b.tones);     // since power-on the person is at the wheel: there is nobody to call
    b.drive();
    b.run(500, e.a, e.why);
    TEST_ASSERT_EQUAL(1, b.tones);
    TEST_ASSERT_EQUAL(e.why == TakeoverReason::SensorMissing ? Alarm::Insist : Alarm::Lost, b.rule.level());
    // The failure went away. QNX says that a driver took over, because a car that lost it asks for that by itself.
    b.car(DriverRequest::Take, chaka::kAsksByItself);
    TEST_ASSERT_EQUAL(3, b.run(9000, Announce::Driver, TakeoverReason::DriverTook));
    b.car(DriverRequest::GiveBack);  // that one is always a finger
    TEST_ASSERT_EQUAL(Alarm::Quiet, b.rule.level());
    TEST_ASSERT_EQUAL(0, b.run(9000, Announce::Driver, TakeoverReason::DriverTook));
  }
}

static void test_the_alarm_stays_quiet_when_a_person_drives() {
  AlarmBox b;
  b.drive();
  TEST_ASSERT_EQUAL(0, b.run(300, Announce::Unsure));                                   // one late decision
  TEST_ASSERT_EQUAL(0, b.run(1000, Announce::Auto, TakeoverReason::PathClear));
  TEST_ASSERT_EQUAL(0, b.run(5000, Announce::Stop, TakeoverReason::Obstacle));
  b.car(DriverRequest::Take);                                                           // a press, while the sensors disagree
  TEST_ASSERT_EQUAL(0, b.run(9000, Announce::Driver, TakeoverReason::SensorsDisagree));
  TEST_ASSERT_EQUAL(0, b.run(9000, Announce::Lost));                                    // the person has the car: nothing to insist on
  b.drive();
  TEST_ASSERT_EQUAL(0, b.run(9000, Announce::Driver, TakeoverReason::DriverTook));
}

// The car stops when it no longer hears QNX, and asks for the driver by itself: no person did, whatever QNX makes of it.
static void test_the_car_that_asks_by_itself_is_no_person() {
  // How long after that request QNX still says AUTO here: a car that is deaf, or a link that comes back.
  for (const uint32_t late : {0u, 100u, 400u}) {
    AlarmBox b;
    b.drive();
    b.car(DriverRequest::Take, chaka::kAsksByItself);
    TEST_ASSERT_EQUAL(late > 0, b.run(late, Announce::Auto, TakeoverReason::PathClear));
    b.look(Announce::Driver, TakeoverReason::DriverTook);
    TEST_ASSERT_EQUAL(Alarm::Insist, b.rule.level());
    b.run(9000, Announce::Driver, TakeoverReason::DriverTook);
    TEST_ASSERT_EQUAL(Alarm::Insist, b.rule.level());
    b.car(DriverRequest::Take);  // the button of the car, while it still hears nothing
    TEST_ASSERT_EQUAL(0, b.run(9000, Announce::Driver, TakeoverReason::DriverTook));
  }
  // It asks the same way when a person has the car: nobody is missing.
  AlarmBox b;
  b.run(1000, Announce::Driver, TakeoverReason::DriverTook);
  b.car(DriverRequest::Take, chaka::kAsksByItself);
  TEST_ASSERT_EQUAL(0, b.run(5000, Announce::Lost));
  TEST_ASSERT_EQUAL(0, b.run(5000, Announce::Driver, TakeoverReason::DriverTook));
  // And a box that was reset does not know who had it, not even when QNX already says that the car was silent.
  for (const bool told : {false, true}) {
    AlarmBox fresh;
    if (told) fresh.run(1000, Announce::Driver, TakeoverReason::CarSilent);
    fresh.car(DriverRequest::Take, chaka::kAsksByItself);
    TEST_ASSERT_EQUAL(1, fresh.run(1000, Announce::Unsure));
    TEST_ASSERT_EQUAL(Alarm::Lost, fresh.rule.level());
    TEST_ASSERT_EQUAL(3, fresh.run(9000, Announce::Driver, TakeoverReason::DriverTook));
    fresh.rule.pressed();
    fresh.car(DriverRequest::Take, chaka::kAsksByItself);  // it goes on asking: somebody has already come
    TEST_ASSERT_EQUAL(0, fresh.run(9000, Announce::Driver, TakeoverReason::DriverTook));
  }
}

// A press answers what has happened, and not what comes after it.
static void test_a_press_before_a_failure_is_no_answer() {
  const struct { Announce a; TakeoverReason why; } ends[] = {{Announce::Lost, TakeoverReason::None}, {Announce::Driver, TakeoverReason::SensorMissing},
      {Announce::Driver, TakeoverReason::CarSilent}, {Announce::Driver, TakeoverReason::NobodyTook}};
  for (const auto& e : ends) {
    AlarmBox b;
    b.drive();
    b.rule.pressed();
    b.look(e.a, e.why);
    TEST_ASSERT_EQUAL(3, b.run(9000, e.a, e.why));
    b.drive();
    b.car(DriverRequest::GiveBack);  // it gave the car away
    b.look(Announce::Auto, TakeoverReason::PathClear);
    TEST_ASSERT_GREATER_THAN(2, b.run(9000, e.a, e.why));
    // Who took the car is there, also when QNX never heard of it: the car has already obeyed.
    b.drive();
    b.car(DriverRequest::Take);
    b.look(Announce::Auto, TakeoverReason::PathClear);
    if (e.why != TakeoverReason::NobodyTook) TEST_ASSERT_EQUAL(0, b.run(400, e.a, e.why));
  }
}

// What the box shows is what QNX says, except where the car knows better.
static void test_the_box_shows_what_the_car_knows() {
  const auto shown = [](const AlarmBox& b, Takeover t, TakeoverReason r) {
    TakeoverDecision d;
    d.decision = t;
    d.reason = r;
    return b.rule.shows(d, b.ms) ? static_cast<int>(d.decision) * 16 + static_cast<int>(d.reason) : -1;
  };
  const auto is = [](Takeover t, TakeoverReason r) { return static_cast<int>(t) * 16 + static_cast<int>(r); };
  const int stop = is(Takeover::Stop, TakeoverReason::Obstacle);
  AlarmBox b;
  b.run(1000, Announce::Driver, TakeoverReason::DriverTook);
  b.car(DriverRequest::None, chaka::kBlockedByHand);
  for (TakeoverReason r : {TakeoverReason::DriverTook, TakeoverReason::SensorsDisagree, TakeoverReason::PilotSilent})
    TEST_ASSERT_EQUAL(stop, shown(b, Takeover::Driver, r));
  for (TakeoverReason r : {TakeoverReason::NobodyTook, TakeoverReason::CarSilent}) TEST_ASSERT_EQUAL(is(Takeover::Driver, r), shown(b, Takeover::Driver, r));
  TEST_ASSERT_EQUAL(is(Takeover::TakeOver, TakeoverReason::LowConfidence), shown(b, Takeover::TakeOver, TakeoverReason::LowConfidence));
  TEST_ASSERT_EQUAL(0, b.run(3000, Announce::Driver, TakeoverReason::DriverTook));                   // that STOP calls nobody
  TEST_ASSERT_EQUAL(is(Takeover::Driver, TakeoverReason::DriverTook), shown(b, Takeover::Driver, TakeoverReason::DriverTook));  // an old frame
  b.drive();
  TEST_ASSERT_EQUAL(is(Takeover::Auto, TakeoverReason::PathClear), shown(b, Takeover::Auto, TakeoverReason::PathClear));
  b.car(DriverRequest::Take, chaka::kAsksByItself | chaka::kBlockedByHand);
  for (Takeover t : {Takeover::Auto, Takeover::Stop, Takeover::TakeOver}) TEST_ASSERT_EQUAL(-1, shown(b, t, TakeoverReason::None));  // it has stopped
  b.look(Announce::Driver, TakeoverReason::DriverTook);
  TEST_ASSERT_EQUAL(is(Takeover::Driver, TakeoverReason::NobodyTook), shown(b, Takeover::Driver, TakeoverReason::DriverTook));
  TEST_ASSERT_EQUAL(is(Takeover::Driver, TakeoverReason::SensorMissing), shown(b, Takeover::Driver, TakeoverReason::SensorMissing));
  b.car(DriverRequest::GiveBack);
  TEST_ASSERT_EQUAL(is(Takeover::Driver, TakeoverReason::DriverTook), shown(b, Takeover::Driver, TakeoverReason::DriverTook));
}

static void test_a_button_does_not_silence_the_warning() {
  AlarmBox b;
  b.drive();
  b.run(5000, Announce::TakeOver, TakeoverReason::LowConfidence, true);
  b.rule.pressed();
  TEST_ASSERT_EQUAL(Alarm::Harder, b.rule.level());  // the autopilot still drives, until QNX says otherwise
  TEST_ASSERT_EQUAL(4, b.run(4000, Announce::TakeOver, TakeoverReason::LowConfidence, true));
}

static void test_two_tones_never_run_together() {
  AlarmBeat b;
  TEST_ASSERT_TRUE(b.due(Alarm::Warn, 5000));
  TEST_ASSERT_FALSE(b.due(Alarm::Harder, 5100));  // the first one still sounds
  TEST_ASSERT_TRUE(b.due(Alarm::Harder, 5600));
  TEST_ASSERT_FALSE(b.due(Alarm::Harder, 6599));
  TEST_ASSERT_TRUE(b.due(Alarm::Harder, 6600));
  TEST_ASSERT_FALSE(b.due(Alarm::Quiet, 6700));   // muted, or answered
  TEST_ASSERT_TRUE(b.due(Alarm::Insist, 6800));   // a new alarm does not wait
  TEST_ASSERT_TRUE(b.due(Alarm::Insist, 9800));
}

// ---- The sounds of the box: which notes, which phrase, and what it plays while it starts.

static uint32_t length_ms(Sound s) {
  uint32_t ms = 0;
  for (uint8_t i = 0; i < tune_of(s).count; ++i) ms += tune_of(s).notes[i].ms;
  return ms;
}

static bool same_notes(Sound s, std::initializer_list<Note> want) {
  const Tune t = tune_of(s);
  if (t.count != want.size()) return false;
  const Note* n = t.notes;
  for (const Note& w : want) {
    if (n->hz != w.hz || n->ms != w.ms) return false;
    ++n;
  }
  return true;
}

// Somebody who is not looking tells "wait" from "act": the first ones are soft, low or single; the others loud and in groups.
static void test_waiting_never_sounds_like_acting() {
  const Sound starts[] = {Sound::Piece1, Sound::Piece2, Sound::Piece3, Sound::Wait, Sound::Link1, Sound::Link2, Sound::Link3};
  for (Sound s : starts) TEST_ASSERT_TRUE(tune_of(s).soft);
  for (Sound s : {Sound::Auto, Sound::Stop, Sound::Driver, Sound::TakeOver, Sound::Harder, Sound::Unsure}) TEST_ASSERT_FALSE(tune_of(s).soft);
  for (Sound s : starts) TEST_ASSERT_EQUAL(s == Sound::Wait ? 3 : 1, tune_of(s).count);
  auto hz = [](Sound s, uint8_t i = 0) { return tune_of(s).notes[i].hz; };
  TEST_ASSERT_TRUE(hz(Sound::Piece1) < hz(Sound::Piece2) && hz(Sound::Piece2) < hz(Sound::Piece3));
  TEST_ASSERT_TRUE(hz(Sound::Link1) < hz(Sound::Link2) && hz(Sound::Link2) < hz(Sound::Link3));
  TEST_ASSERT_TRUE(hz(Sound::Piece3) < hz(Sound::Link1));  // not one more note of the animation
  TEST_ASSERT_TRUE(hz(Sound::Wait) < hz(Sound::Piece1) && hz(Sound::Wait, 2) < hz(Sound::Piece1));
  TEST_ASSERT_TRUE(tune_of(Sound::Wait).notes[1].hz == 0 && tune_of(Sound::Wait).notes[1].ms >= kPaintGapMs);  // the picture moves between its notes
  TEST_ASSERT_TRUE(hz(Sound::Unsure) > hz(Sound::Unsure, 2) && hz(Sound::Unsure, 2) > hz(Sound::Unsure, 4));
  TEST_ASSERT_EQUAL(5, tune_of(Sound::Unsure).count);
  for (Sound s : {Sound::Piece1, Sound::Piece2, Sound::Piece3}) TEST_ASSERT_TRUE(length_ms(s) <= 50);  // about one frame of the animation
  TEST_ASSERT_EQUAL(0, tune_of(Sound::None).count);
}

// These were heard and chosen: another change must not move them.
static void test_the_tones_of_before_stay() {
  TEST_ASSERT_TRUE(same_notes(Sound::Auto, {{660, 80}, {0, 25}, {990, 120}}));
  TEST_ASSERT_TRUE(same_notes(Sound::Stop, {{330, 260}}));
  TEST_ASSERT_TRUE(same_notes(Sound::Driver, {{770, 110}, {0, 60}, {770, 110}}));
  TEST_ASSERT_TRUE(same_notes(Sound::TakeOver, {{1047, 70}, {0, 30}, {1047, 70}, {0, 30}, {1047, 70}}));
  TEST_ASSERT_TRUE(same_notes(Sound::Harder, {{1568, 45}, {0, 25}, {1568, 45}, {0, 25}, {1568, 45}, {0, 25}, {1568, 45}}));
}

static void test_a_note_starts_and_ends_in_silence() {
  for (bool soft : {false, true}) {
    float top = 0;
    for (uint32_t i = 0; i < 720; ++i) {
      const float v = note_level(soft, i, 720, 16000);
      TEST_ASSERT_TRUE(v >= 0 && v <= 1);
      if (v > top) top = v;
    }
    TEST_ASSERT_TRUE(top > 0.95f);
    TEST_ASSERT_TRUE(note_level(soft, 0, 720, 16000) < 0.02f && note_level(soft, 719, 720, 16000) < 0.02f);
  }
  TEST_ASSERT_TRUE(note_level(true, 400, 720, 16000) < 0.5f * note_level(false, 400, 720, 16000));  // a soft one fades all along
}

static void test_each_alarm_and_state_has_its_sound_and_phrase() {
  TEST_ASSERT_EQUAL(Sound::TakeOver, sound_of(Alarm::Warn));
  TEST_ASSERT_EQUAL(Sound::Harder, sound_of(Alarm::Harder));
  TEST_ASSERT_EQUAL(Sound::Harder, sound_of(Alarm::Insist));
  TEST_ASSERT_EQUAL(Sound::Unsure, sound_of(Alarm::Lost));
  TEST_ASSERT_EQUAL(Sound::None, sound_of(Alarm::Quiet));
  TEST_ASSERT_EQUAL(Sound::Unsure, sound_of(Announce::Unsure));
  TEST_ASSERT_EQUAL(Sound::Unsure, sound_of(Announce::Lost));
  TEST_ASSERT_EQUAL(Sound::Auto, sound_of(Announce::Auto));
  // By themselves.
  TEST_ASSERT_EQUAL(Phrase::TakeOver, phrase_after(Alarm::Warn, 0));
  TEST_ASSERT_EQUAL(Phrase::None, phrase_after(Alarm::Warn, 1));
  TEST_ASSERT_EQUAL(Phrase::TakeOver, phrase_after(Alarm::Harder, 0));
  TEST_ASSERT_EQUAL(Phrase::ConnectionLost, phrase_after(Alarm::Lost, 0));
  TEST_ASSERT_EQUAL(Phrase::TakeOver, phrase_after(Alarm::Lost, 1));
  TEST_ASSERT_EQUAL(Phrase::None, phrase_after(Alarm::Lost, 2));
  TEST_ASSERT_EQUAL(Phrase::None, phrase_after(Alarm::Insist, 0));
  TEST_ASSERT_EQUAL(Phrase::None, phrase_after(Alarm::Quiet, 0));
  // With the button.
  TEST_ASSERT_EQUAL(Phrase::AutopilotOn, phrase_of(Announce::Auto));
  TEST_ASSERT_EQUAL(Phrase::Stopped, phrase_of(Announce::Stop));
  TEST_ASSERT_EQUAL(Phrase::YouAreDriving, phrase_of(Announce::Driver));
  TEST_ASSERT_EQUAL(Phrase::TakeOver, phrase_of(Announce::TakeOver));
  TEST_ASSERT_EQUAL(Phrase::ConnectionLost, phrase_of(Announce::Unsure));
}

// The names go to the serial port and come back in "demo <name>": each one belongs to one sound.
static void test_every_sound_is_found_by_its_name() {
  for (uint8_t i = 1; i < kSoundCount; ++i) TEST_ASSERT_EQUAL(i, sound_named(sound_name(static_cast<Sound>(i))));
  for (uint8_t i = 1; i < kPhraseCount; ++i) {
    TEST_ASSERT_EQUAL(i, phrase_named(phrase_name(static_cast<Phrase>(i))));
    TEST_ASSERT_EQUAL(Sound::None, sound_named(phrase_name(static_cast<Phrase>(i))));
  }
  TEST_ASSERT_EQUAL(Sound::None, sound_named("5"));
}

// The start as loop() runs it: one look every 5 ms, 192 frames of animation at 24 per second.
struct StartBox {
  StartSounds rule;
  StartView v;
  uint32_t ms = 0, intro_ms = 0;
  Sound heard[24] = {};
  uint32_t at[24] = {};
  int n = 0;
  void run_to(uint32_t end_ms) {
    for (; ms < end_ms; ms += 5) {
      const uint32_t frame = (ms - intro_ms) * 24 / 1000;
      v.intro_frame = frame < 192 ? static_cast<int>(frame) : -1;
      const Sound s = rule.next(v, ms);
      if (s != Sound::None && n < 24) at[n] = ms, heard[n++] = s;
    }
  }
  void expect(std::initializer_list<Sound> want) {
    TEST_ASSERT_EQUAL(want.size(), n);
    int i = 0;
    for (Sound s : want) TEST_ASSERT_EQUAL(s, heard[i++]);
    for (i = 1; i < n; ++i) TEST_ASSERT_TRUE(at[i] - at[i - 1] >= 500);  // never two together
  }
};

static void test_the_pieces_of_the_animation_have_their_notes() {
  StartBox b;
  b.v.can_up = b.v.wifi_up = b.v.qnx_up = false;
  b.run_to(7900);
  b.expect({Sound::Piece1, Sound::Piece2, Sound::Piece3});
  const uint32_t lands[] = {1130, 1730, 2330};  // when planks 2, 5 and 8 land, in the clip
  for (int i = 0; i < 3; ++i) TEST_ASSERT_TRUE(b.at[i] + 25 >= lands[i] && b.at[i] <= lands[i] + 45);
  // The animation plays again, from the serial port: so do its notes, and the one for waiting does not come back.
  b.run_to(9000);
  b.intro_ms = b.ms;
  b.run_to(20000);
  b.expect({Sound::Piece1, Sound::Piece2, Sound::Piece3, Sound::Wait, Sound::Piece1, Sound::Piece2, Sound::Piece3});
}

static void test_waiting_sounds_once_and_each_link_higher() {
  StartBox b;
  b.run_to(600);
  b.v.can_up = true;        // before the notes of the pieces: it waits for them to end
  b.run_to(10000);
  b.v.wifi_up = true;
  b.run_to(12000);
  b.v.wifi_up = false;      // it drops and comes back: that is not a new arrival
  b.run_to(13000);
  b.v.wifi_up = true;
  b.run_to(14000);
  b.v.qnx_up = true;
  b.run_to(60000);
  b.expect({Sound::Piece1, Sound::Piece2, Sound::Piece3, Sound::Link1, Sound::Wait, Sound::Link2, Sound::Link3});
  TEST_ASSERT_TRUE(b.at[4] >= 8000 && b.at[4] < 8100);  // with the words that say the same

  StartBox all;             // everything is there when the animation ends: nothing to wait for
  all.v.can_up = all.v.wifi_up = true;
  all.run_to(5000);
  all.v.qnx_up = true;
  all.run_to(30000);
  all.expect({Sound::Piece1, Sound::Piece2, Sound::Piece3, Sound::Link1, Sound::Link2, Sound::Link3});
}

static void test_an_alarm_silences_the_start() {
  StartBox b;
  b.run_to(5000);
  b.v.alarm = true;         // TAKE OVER: the box was reset while the car drove
  b.v.can_up = b.v.wifi_up = true;
  b.run_to(15000);
  b.v.alarm = false;
  b.run_to(20000);
  b.v.qnx_up = true;
  b.run_to(30000);
  b.expect({Sound::Piece1, Sound::Piece2, Sound::Piece3, Sound::Link3});
}

static void test_a_lost_link_calls_with_its_own_sound() {
  AlarmBox b;
  b.drive();
  b.run(500, Announce::Lost);
  TEST_ASSERT_EQUAL(Alarm::Lost, b.rule.level());
  TEST_ASSERT_TRUE(b.beat.first());
  TEST_ASSERT_EQUAL(3, b.run(9000, Announce::Lost));  // every three seconds
  TEST_ASSERT_FALSE(b.beat.first());                  // the phrases do not repeat
  b.rule.pressed();
  TEST_ASSERT_EQUAL(0, b.run(9000, Announce::Lost));
  // Nobody took the car after a warning: that is not a lost link, until one is lost.
  b.drive();
  b.run(3000, Announce::TakeOver, TakeoverReason::LowConfidence);
  b.run(3000, Announce::Driver, TakeoverReason::NobodyTook);
  TEST_ASSERT_EQUAL(Alarm::Insist, b.rule.level());
  b.run(1000, Announce::Unsure);
  TEST_ASSERT_EQUAL(Alarm::Lost, b.rule.level());
}

static void test_the_phrase_follows_the_first_tone_alone() {
  AlarmBeat b;
  TEST_ASSERT_TRUE(b.due(Alarm::Warn, 1000) && b.first());
  TEST_ASSERT_FALSE(b.due(Alarm::Warn, 3000));
  TEST_ASSERT_TRUE(b.due(Alarm::Warn, 3200) && !b.first());
  TEST_ASSERT_TRUE(b.due(Alarm::Harder, 5000) && b.first());   // once more when it gets harder
  TEST_ASSERT_TRUE(b.due(Alarm::Harder, 6150) && !b.first());  // the phrase made it a little late
  TEST_ASSERT_TRUE(b.due(Alarm::Harder, 7150) && !b.first());
}

// ---- Screen clips: a small pack with the real clip lengths at 24 fps and 4-byte "JPEGs".

static const uint16_t kClipLen[kClipCount] = {192, 48, 24, 48, 19, 36, 19, 72, 36, 48, 24, 24};

struct TestPack {
  uint8_t bytes[kPackHeaderLen + kPackEntryLen * (kClipCount + 600) + 4] = {};
  size_t len = 0;
  static void put(uint8_t* p, uint32_t v, int n) {
    for (int i = 0; i < n; ++i) p[i] = static_cast<uint8_t>(v >> (8 * i));
  }
  // The CRC-32 written the plain way, so it checks the one of the library.
  static uint32_t crc(const uint8_t* p, size_t n) {
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; ++i)
      for (int b = 0; b < 8; ++b) c = ((c ^ (p[i] >> b)) & 1) ? (c >> 1) ^ 0xEDB88320u : c >> 1;
    return ~c;
  }
  TestPack() {
    uint16_t total = 0;
    for (uint16_t n : kClipLen) total += n;
    const size_t index = kPackEntryLen * (kClipCount + total), data = kPackHeaderLen + index;
    len = data + 4;
    memcpy(bytes, "CHKCLIP1", 8);
    put(bytes + 8, 320, 2), put(bytes + 10, 240, 2), bytes[12] = 24, bytes[13] = kClipCount;
    put(bytes + 14, total, 2), put(bytes + 16, len, 4);
    uint8_t* e = bytes + kPackHeaderLen;
    uint16_t first = 0;
    for (uint8_t i = 0; i < kClipCount; ++i, e += kPackEntryLen) {
      e[0] = i, put(e + 2, first, 2), put(e + 4, kClipLen[i], 2);
      first += kClipLen[i];
    }
    for (uint8_t i = 0; i < kClipCount; ++i) {
      for (uint16_t f = 0; f < kClipLen[i]; ++f, e += kPackEntryLen) {
        const bool leave = i == static_cast<uint8_t>(ClipId::AutoLoop) && f % 12 == 0;  // every half second
        put(e, data, 4), put(e + 4, 4u | (leave ? 0x80000000u : 0), 4);
      }
    }
    memcpy(bytes + data, "\xFF\xD8\xFF\xD9", 4);
    seal();
  }
  void seal() { put(bytes + 20, crc(bytes + kPackHeaderLen, len - 4 - kPackHeaderLen), 4); }
};

static ClipInput heard(Takeover d, TakeoverReason r) {
  ClipInput in;
  in.can_up = in.wifi_up = in.qnx_up = true;
  TakeoverDecision w;
  w.decision = d;
  w.reason = r;
  read_decision(true, true, w, in);
  return in;
}
static const ClipInput kAuto = heard(Takeover::Auto, TakeoverReason::PathClear), kStop = heard(Takeover::Stop, TakeoverReason::Obstacle),
                       kButton = heard(Takeover::Driver, TakeoverReason::DriverTook), kFault = heard(Takeover::Driver, TakeoverReason::SensorsDisagree);

// Row 10 of manual_drive.h on the box: while the person drives, a sensor that the car says does not answer is the cause.
static void test_the_box_says_a_sensor_is_missing_while_the_person_drives() {
  for (const uint8_t flags : {kLaserValid, kUltrasonicValid, uint8_t(0)}) {
    ClipInput in = kButton;
    note_sensors(in, true, flags);
    TEST_ASSERT_TRUE(in.caption == Caption::SensorMissing && in.warning);
    ClipInput stop = kStop, gone = kButton;  // an obstacle keeps its own cause; and a car that is not heard says nothing
    note_sensors(stop, true, flags);
    note_sensors(gone, false, flags);
    TEST_ASSERT_TRUE(stop.caption == kStop.caption && gone.caption == Caption::YouAreDriving);
  }
  ClipInput in = kButton;
  note_sensors(in, true, kLaserValid | kUltrasonicValid);
  TEST_ASSERT_TRUE(in.caption == Caption::YouAreDriving && !in.warning);
}

static void test_clip_pack_reads_frames() {
  static TestPack t;
  ClipPack p;
  TEST_ASSERT_EQUAL(PackError::None, p.open(t.bytes, sizeof(t.bytes)));
  TEST_ASSERT_EQUAL(24, p.fps());
  TEST_ASSERT_EQUAL(72, p.count(ClipId::Warning));
  size_t n = 0;
  TEST_ASSERT_NOT_NULL(p.jpeg(ClipId::StopToDriver, 23, n));
  TEST_ASSERT_EQUAL(4, n);
  TEST_ASSERT_NULL(p.jpeg(ClipId::StopToDriver, 24, n));
  TEST_ASSERT_TRUE(p.exit_at(ClipId::AutoLoop, 36));
  TEST_ASSERT_FALSE(p.exit_at(ClipId::AutoLoop, 35));
}

static void test_clip_pack_refuses_damage() {
  static TestPack t;
  ClipPack p;
  static uint8_t erased[64];
  memset(erased, 0xFF, sizeof(erased));
  TEST_ASSERT_EQUAL(PackError::Magic, p.open(erased, sizeof(erased)));
  TEST_ASSERT_FALSE(p.ok());
  TEST_ASSERT_EQUAL(PackError::Short, p.open(t.bytes, 10));
  TEST_ASSERT_EQUAL(PackError::Shape, p.open(t.bytes, t.len - 1));  // cut while flashing
  uint8_t* frame = t.bytes + kPackHeaderLen + kPackEntryLen * (kClipCount + 5);
  frame[0] ^= 1;
  TEST_ASSERT_EQUAL(PackError::Crc, p.open(t.bytes, t.len));
  TestPack::put(frame, 0x7FFFFFF0u, 4);  // outside the pack, with a good CRC
  t.seal();
  TEST_ASSERT_EQUAL(PackError::Frame, p.open(t.bytes, t.len));
  TEST_ASSERT_FALSE(p.ok());
}

// Plays until the clip changes and returns how many frames that took.
static int until(ClipPlayer& player, const ClipInput& in, ClipId c, int limit = 400) {
  for (int i = 1; i <= limit; ++i) {
    const Shot s = player.next(in);
    if (s.clip == c && s.light == 255) return i;
  }
  return -1;
}

// The clip plays, and soon enough. until() gives -1 when it never does, and that is below any limit.
static void plays_within(int limit, ClipPlayer& player, const ClipInput& in, ClipId c) {
  const int frames = until(player, in, c);
  TEST_ASSERT_GREATER_THAN(0, frames);
  TEST_ASSERT_LESS_OR_EQUAL(limit, frames);
}

static void test_intro_never_stops() {
  static TestPack t;
  ClipPack p;
  p.open(t.bytes, t.len);
  ClipPlayer player(p);
  ClipInput in;  // nothing answers
  const int n = p.count(ClipId::Intro);
  Shot s;
  for (int i = 0; i < n; ++i) {
    in.can_up = i >= 40;
    in.wifi_up = i >= 60;
    in.caption = Caption::GuardSilent;
    name_cause(in, false);
    s = player.next(in);
    TEST_ASSERT_TRUE(s.clip == ClipId::Intro);
    TEST_ASSERT_EQUAL(i, s.frame);
    TEST_ASSERT_FALSE(s.word);  // only the name of the project
    TEST_ASSERT_EQUAL(Caption::None, s.caption);
  }
  s = player.next(in);  // it ends in DRIVER, without a blackout: the person is at the wheel and the box waits for QNX
  TEST_ASSERT_TRUE(s.clip == ClipId::HomeLoop && s.frame == 0 && s.light == 255);
  TEST_ASSERT_TRUE(s.word);
  TEST_ASSERT_EQUAL(Caption::WaitQnx, s.caption);
}

static Caption cause_without_decision(bool can, bool wifi, bool qnx, bool qnx_ever) {
  ClipInput in;
  in.can_up = can, in.wifi_up = wifi, in.qnx_up = qnx;
  name_cause(in, qnx_ever);
  return in.caption;
}

static void test_the_cause_names_the_missing_link() {
  TEST_ASSERT_EQUAL(Caption::WaitCan, cause_without_decision(false, false, false, false));  // just powered on
  TEST_ASSERT_EQUAL(Caption::WaitWifi, cause_without_decision(true, false, false, false));
  TEST_ASSERT_EQUAL(Caption::WaitQnx, cause_without_decision(true, true, false, false));
  TEST_ASSERT_EQUAL(Caption::QnxLost, cause_without_decision(true, true, false, true));     // it was there and it is gone
  TEST_ASSERT_EQUAL(Caption::QnxLost, cause_without_decision(false, true, false, true));    // the CAN bus does not explain it
  TEST_ASSERT_EQUAL(Caption::NoWifi, cause_without_decision(true, false, false, true));
  TEST_ASSERT_EQUAL(Caption::NoWifi, cause_without_decision(true, false, true, true));      // QNX still counts as up for a moment
  TEST_ASSERT_EQUAL(Caption::GuardSilent, cause_without_decision(true, true, true, true));  // QNX answers but no decision came
}

// At power-on nobody has decided: DRIVER, waiting. Once QNX has decided, the same silence is UNSURE.
static void test_waiting_is_driver_and_losing_is_unsure() {
  for (int links = 0; links < 8; ++links) {
    ClipInput in;
    in.can_up = links & 1, in.wifi_up = links & 2, in.qnx_up = links & 4;
    ClipInput later = in;
    name_cause(in, false);
    TEST_ASSERT_TRUE(in.scene == Scene::Home && !in.warning);
    TEST_ASSERT_TRUE(in.caption == Caption::WaitCan || in.caption == Caption::WaitWifi || in.caption == Caption::WaitQnx);
    name_cause(later, true);
    TEST_ASSERT_TRUE(later.scene == Scene::Unsure);
    TEST_ASSERT_TRUE(later.caption == Caption::NoWifi || later.caption == Caption::QnxLost || later.caption == Caption::GuardSilent);
  }
}

static void test_a_fresh_decision_keeps_its_own_cause() {
  ClipInput in = kAuto;
  in.wifi_up = in.qnx_up = in.can_up = false;
  name_cause(in, true);
  TEST_ASSERT_EQUAL(Caption::PathClear, in.caption);
  in = kFault;
  in.can_up = false;
  name_cause(in, false);
  TEST_ASSERT_EQUAL(Caption::SensorsDisagree, in.caption);
}

static void test_the_words_wait_for_the_end_of_the_intro() {
  static TestPack t;
  ClipPack p;
  p.open(t.bytes, t.len);
  ClipPlayer player(p);
  ClipInput in;
  in.can_up = in.wifi_up = in.qnx_up = true;  // every link is up, and QNX has not decided: the intro goes on
  name_cause(in, false);
  Shot s;
  for (int i = 0; i < p.count(ClipId::Intro); ++i) {
    s = player.next(in);
    TEST_ASSERT_TRUE(s.clip == ClipId::Intro && !s.word && s.caption == Caption::None);
  }
  s = player.next(in);
  TEST_ASSERT_TRUE(s.word);
  TEST_ASSERT_EQUAL(Caption::WaitQnx, s.caption);
}

static void test_clip_routes() {
  static TestPack t;
  ClipPack p;
  p.open(t.bytes, t.len);
  const struct { const ClipInput* from; ClipId loop; const ClipInput* to; ClipId via; } routes[] = {
      {&kButton, ClipId::HomeLoop, &kAuto, ClipId::HomeToAuto},   {&kAuto, ClipId::AutoLoop, &kStop, ClipId::AutoToStop},
      {&kStop, ClipId::StopLoop, &kAuto, ClipId::StopToAuto},     {&kAuto, ClipId::AutoLoop, &kFault, ClipId::Warning},
      {&kAuto, ClipId::AutoLoop, &kButton, ClipId::AutoToDriver}, {&kStop, ClipId::StopLoop, &kButton, ClipId::StopToDriver},
      {&kStop, ClipId::StopLoop, &kFault, ClipId::StopToDriver},
  };
  for (const auto& r : routes) {
    ClipPlayer player(p);
    player.skip_intro();
    TEST_ASSERT_GREATER_THAN(0, until(player, *r.from, r.loop));
    TEST_ASSERT_GREATER_THAN(0, until(player, *r.to, r.via));
    Shot s = player.next(*r.to);
    TEST_ASSERT_EQUAL(1, s.frame);  // the clip starts at its first frame and nothing is skipped
    for (uint16_t i = 2; i < p.count(r.via); ++i) s = player.next(*r.to);
    TEST_ASSERT_EQUAL(p.count(r.via) - 1, s.frame);
    s = player.next(*r.to);
    TEST_ASSERT_EQUAL(0, s.frame);
    TEST_ASSERT_TRUE(s.clip == (r.to == &kAuto ? ClipId::AutoLoop : r.to == &kStop ? ClipId::StopLoop : ClipId::HomeLoop));
  }
}

static void test_auto_is_left_within_half_a_second() {
  static TestPack t;
  ClipPack p;
  p.open(t.bytes, t.len);
  for (int wait = 0; wait < 48; ++wait) {
    ClipPlayer player(p);
    player.skip_intro();
    until(player, kAuto, ClipId::AutoLoop);
    for (int i = 0; i < wait; ++i) player.next(kAuto);
    Shot s = player.next(kStop);
    TEST_ASSERT_EQUAL(Caption::ObstacleAhead, s.caption);  // the words never wait for the clip
    if (s.clip != ClipId::AutoToStop) plays_within(11, player, kStop, ClipId::AutoToStop);
  }
}

static void test_blackout_when_there_is_no_clip() {
  static TestPack t;
  ClipPack p;
  p.open(t.bytes, t.len);
  ClipPlayer player(p);
  player.skip_intro();
  until(player, kButton, ClipId::HomeLoop);
  Shot s = player.next(kStop);  // no clip goes from the driver to a stop. At once, at any frame
  TEST_ASSERT_LESS_THAN(255, s.light);
  TEST_ASSERT_EQUAL(Caption::ObstacleAhead, s.caption);
  uint8_t last = s.light;
  int steps = 1;
  while ((s = player.next(kStop)).light < 255) {
    TEST_ASSERT_LESS_OR_EQUAL(last, s.light);
    last = s.light;
    ++steps;
  }
  TEST_ASSERT_EQUAL(8, steps);  // a third of a second
  TEST_ASSERT_EQUAL(0, last);
  TEST_ASSERT_TRUE(s.clip == ClipId::StopLoop && s.frame == 0);
}

static void test_long_clip_is_cut_when_the_decision_changes() {
  static TestPack t;
  ClipPack p;
  p.open(t.bytes, t.len);
  ClipPlayer player(p);
  player.skip_intro();
  until(player, kAuto, ClipId::AutoLoop);
  until(player, kFault, ClipId::Warning);
  TEST_ASSERT_LESS_THAN(255, player.next(kAuto).light);  // 3 s of warning do not outlive their cause
  plays_within(9, player, kAuto, ClipId::AutoLoop);
}

// Nobody decides: UNSURE, with its own picture from any other state, and back to the one of QNX when it answers again.
static void test_without_a_decision_the_box_is_unsure() {
  static TestPack t;
  ClipPack p;
  p.open(t.bytes, t.len);
  const ClipInput lost;
  const struct { const ClipInput* from; ClipId loop; } starts[] = {{&kAuto, ClipId::AutoLoop}, {&kStop, ClipId::StopLoop}, {&kButton, ClipId::HomeLoop}};
  for (const auto& start : starts) {
    ClipPlayer player(p);
    player.skip_intro();
    until(player, *start.from, start.loop);
    Shot s = player.next(lost);
    TEST_ASSERT_TRUE(s.word);
    TEST_ASSERT_EQUAL(Caption::GuardSilent, s.caption);  // the words change at once
    if (start.from == &kAuto && s.clip != ClipId::ToUnsure) plays_within(11, player, lost, ClipId::ToUnsure);
    TEST_ASSERT_GREATER_THAN(0, until(player, lost, ClipId::UnsureLoop));
    for (int i = 0; i < 200; ++i) TEST_ASSERT_TRUE(player.next(lost).clip == ClipId::UnsureLoop);  // and it stays there
    TEST_ASSERT_GREATER_THAN(0, until(player, kFault, ClipId::HomeLoop));  // QNX is back and says DRIVER
  }
}

// TAKE OVER as QNX sends it: with the seconds left, and asking harder or not.
static ClipInput warned(uint8_t seconds, bool raised) {
  ClipInput in = kAuto;
  TakeoverDecision d;
  d.decision = Takeover::TakeOver;
  d.reason = TakeoverReason::SensorMissing;
  d.seconds_left = seconds;
  d.raised = raised;
  read_decision(true, true, d, in);
  return in;
}

static void test_the_warning_counts_down() {
  const ClipInput calm = warned(10, false), harder = warned(6, true);
  TEST_ASSERT_TRUE(calm.seconds == 10 && !calm.raised && harder.seconds == 6 && harder.raised);
  TEST_ASSERT_EQUAL(10, text_shot(calm).seconds);             // with no clips, the same countdown
  TEST_ASSERT_FALSE(text_shot(calm) == text_shot(harder));    // each number is painted
  TEST_ASSERT_TRUE(may_wait(text_shot(calm), warned(9, false)));  // but it does not break into a sound
  TEST_ASSERT_FALSE(may_wait(text_shot(calm), warned(10, true)));  // asking harder does
  ClipInput after = harder;
  read_decision(true, true, TakeoverDecision(), after);
  TEST_ASSERT_TRUE(after.seconds == 0 && !after.raised);      // nothing of the warning is left behind
  after = harder;
  read_decision(true, false, TakeoverDecision(), after);
  TEST_ASSERT_TRUE(after.seconds == 0 && !after.raised && !after.take_over);
}

static bool on_the_road(ClipId c) { return c == ClipId::AutoLoop || c == ClipId::Warning || c == ClipId::AutoToDriver || c == ClipId::ToUnsure; }

// The picture of the warning is the road of AUTO, because the car goes on, but amber and dark. And it does not turn green
// again on its way to DRIVER or UNSURE: that would look as if the autopilot had solved it.
static void test_the_warning_never_looks_like_auto() {
  static TestPack t;
  ClipPack p;
  p.open(t.bytes, t.len);
  const ClipInput lost;
  for (const ClipInput* next : {&kFault, &kButton, &lost}) {
    ClipPlayer player(p);
    player.skip_intro();
    until(player, kAuto, ClipId::AutoLoop);
    TEST_ASSERT_FALSE(player.next(kAuto).amber);
    Shot s = player.next(warned(10, false));  // at once, at any frame
    TEST_ASSERT_TRUE(s.amber && s.take_over && s.seconds == 10 && s.clip == ClipId::AutoLoop);
    for (int i = 0; i < 100; ++i) {
      s = player.next(warned(9, false));
      TEST_ASSERT_TRUE(s.amber && s.clip == ClipId::AutoLoop);
      TEST_ASSERT_EQUAL(kWarnLight, s.light);
    }
    int road = 0;
    for (int i = 0; i < 100; ++i) {
      s = player.next(*next);
      TEST_ASSERT_TRUE(s.seconds == 0 && !s.take_over);
      if (!on_the_road(s.clip)) continue;
      ++road;
      TEST_ASSERT_TRUE(s.amber);
    }
    TEST_ASSERT_GREATER_THAN(20, road);
    TEST_ASSERT_FALSE(s.amber);                                       // it got to the loop of the new state
    TEST_ASSERT_GREATER_THAN(0, until(player, kAuto, ClipId::AutoLoop));
    TEST_ASSERT_FALSE(player.next(kAuto).amber);                      // AUTO is green again
  }
}

static void test_any_decision_ends_the_intro() {
  static TestPack t;
  ClipPack p;
  p.open(t.bytes, t.len);
  ClipInput called;  // no decision, but an alarm sounds
  called.ends_intro = true;
  const struct { ClipInput in; ClipId clip; } ends[] = {{warned(8, false), ClipId::AutoLoop}, {kAuto, ClipId::AutoLoop}, {kStop, ClipId::StopLoop},
      {kButton, ClipId::HomeLoop}, {heard(Takeover::Driver, TakeoverReason::CarSilent), ClipId::HomeLoop}, {called, ClipId::UnsureLoop}};
  for (const auto& e : ends) {
    for (int at = 0; at < 100; at += 33) {  // the box was reset while QNX was deciding
      ClipPlayer player(p);
      Shot s;
      for (int i = 0; i < at; ++i) s = player.next(ClipInput());
      TEST_ASSERT_TRUE(may_wait(s, ClipInput()));  // a note of the intro holds it
      TEST_ASSERT_FALSE(may_wait(s, e.in));
      s = player.next(e.in);
      TEST_ASSERT_TRUE(s.word && s.caption == e.in.caption && s.seconds == e.in.seconds && s.clip == e.clip);
    }
  }
}

// The pulse belongs to the warning that asks harder, and to no other moment.
static void test_the_pulse_of_the_warning() {
  Pulse p;
  for (int i = 0; i < 100; ++i) TEST_ASSERT_FALSE(p.next(false, 24));
  for (int i = 0; i < 96; ++i) TEST_ASSERT_EQUAL(i % 24 < 12, p.next(true, 24));  // it starts strong, half of each second
  TEST_ASSERT_FALSE(p.next(false, 24));
  TEST_ASSERT_TRUE(p.next(true, 24));
  // A tone every second that holds the picture for 9 periods: the strong half is on screen when each one starts.
  bool strong = true;
  for (int tone = 0; tone < 6; ++tone) {
    TEST_ASSERT_TRUE(strong);
    p.restart();
    for (int i = 0; i < 24 - 9; ++i) strong = p.next(true, 24), TEST_ASSERT_EQUAL(i >= 12, strong);
  }
  ClipInput in = warned(5, true);
  TEST_ASSERT_FALSE(text_shot(in).flash);
  in.flash = true;
  TEST_ASSERT_TRUE(text_shot(in).flash);
  in.take_over = false;
  TEST_ASSERT_FALSE(text_shot(in).flash);
}

// The same causes as DRIVER, under another word.
static void test_the_warning_has_its_word_and_its_cause() {
  const ClipInput asks = warned(7, false);
  TEST_ASSERT_TRUE(asks.scene == Scene::Auto && asks.take_over && !asks.warning && asks.caption == Caption::SensorMissing);
  TEST_ASSERT_TRUE(text_shot(asks).take_over);
  TEST_ASSERT_FALSE(text_shot(kAuto).take_over);
  const ClipInput over = heard(Takeover::Driver, TakeoverReason::SensorMissing);  // the same cause under another word
  TEST_ASSERT_TRUE(over.scene == Scene::Home && !over.take_over);
  TEST_ASSERT_TRUE(may_wait(text_shot(asks), asks));
  TEST_ASSERT_FALSE(may_wait(text_shot(asks), over));
}

// Nobody answered: DRIVER, and the cause is that. The first press changes the cause, and nothing else on the screen.
static void test_the_end_of_a_warning_names_who_answered() {
  TakeoverDecision d;
  d.reason = TakeoverReason::NobodyTook;
  d.still_wrong = TakeoverReason::SensorMissing;
  ClipInput in;
  read_decision(true, true, d, in);
  TEST_ASSERT_TRUE(in.scene == Scene::Home && in.warning && !in.take_over);
  TEST_ASSERT_EQUAL(Caption::NobodyTook, in.caption);
  const Shot nobody = text_shot(in);
  d.reason = TakeoverReason::DriverTook;
  read_decision(true, true, d, in);
  TEST_ASSERT_TRUE(in.scene == Scene::Home && !in.warning);
  TEST_ASSERT_EQUAL(Caption::YouAreDriving, in.caption);
  TEST_ASSERT_FALSE(may_wait(nobody, in));  // at once, also while a tone sounds
}

static void test_stale_decision_is_never_shown() {
  ClipInput in;
  TakeoverDecision d;
  d.decision = Takeover::Auto;
  d.reason = TakeoverReason::PathClear;
  for (int i = 0; i < 3; ++i) {
    read_decision(i & 1, i >> 1, d, in);
    TEST_ASSERT_TRUE(in.scene == Scene::Unsure && !in.warning && in.caption == Caption::GuardSilent);
  }
  // A fault that QNX does answer is DRIVER with its cause, not UNSURE.
  d.decision = Takeover::Driver;
  for (TakeoverReason why : {TakeoverReason::CarSilent, TakeoverReason::SensorMissing, TakeoverReason::SensorsDisagree, TakeoverReason::PilotSilent}) {
    d.reason = why;
    read_decision(true, true, d, in);
    TEST_ASSERT_TRUE(in.scene == Scene::Home && in.warning);
  }
}

// --- the strips and the pace of the car screen

static void test_strip_packs_and_clips_a_block() {
  uint16_t px[4 * 2] = {};
  chaka::Strip s = {px, 4, 2, 16};                                 // lines 16 and 17 of a frame 4 pixels wide
  const uint8_t rgb[2 * 2 * 3] = {1, 1, 1, 255, 0, 0, 2, 2, 2, 0, 0, 255};  // the right column: red, then blue
  strip_block(s, rgb, -1, 16, 2, 2, 255, false);                   // the left column falls outside
  TEST_ASSERT_EQUAL_HEX16(0x00F8, px[0]);                          // 0xF800 with the high byte first
  TEST_ASSERT_EQUAL_HEX16(0x1F00, px[4]);
  TEST_ASSERT_EQUAL_HEX16(0, px[1]);
  strip_block(s, rgb, 0, 15, 2, 2, 255, true);                     // only its second line is in the strip
  TEST_ASSERT_EQUAL_HEX16(0x00F8, px[1]);                          // blue, on a panel that swaps red and blue
  TEST_ASSERT_EQUAL_HEX16(0x1F00, px[4]);
  strip_block(s, rgb, 0, 16, 2, 2, 0, false);
  TEST_ASSERT_EQUAL_HEX16(0, px[1]);                               // light 0 is black
}

// The road of AUTO, painted as a warning: only what is green changes.
static void test_strip_paints_green_as_amber() {
  uint16_t px[5] = {};
  chaka::Strip s = {px, 5, 1, 0};
  const uint8_t rgb[5 * 3] = {32, 224, 40, 120, 80, 40, 59, 130, 246, 244, 246, 248, 0, 4, 0};
  strip_block(s, rgb, 0, 0, 5, 1, 255, false, true);
  TEST_ASSERT_EQUAL_HEX16(panel_color(224, 155, 0, false), px[0]);   // the lit road
  TEST_ASSERT_EQUAL_HEX16(panel_color(120, 80, 40, false), px[1]);   // the wooden floor
  TEST_ASSERT_EQUAL_HEX16(panel_color(59, 130, 246, false), px[2]);  // the blue of DRIVER
  TEST_ASSERT_EQUAL_HEX16(panel_color(244, 246, 248, false), px[3]);
  TEST_ASSERT_EQUAL_HEX16(panel_color(4, 3, 0, false), px[4]);
  strip_block(s, rgb, 0, 0, 5, 1, 127, true, true);                  // half the light, on a panel that swaps red and blue
  TEST_ASSERT_EQUAL_HEX16(panel_color(112, 77, 0, true), px[0]);
}

// The fast way from the JPEG blocks against the plain one: the RGB of the decoder, with its dither, through strip_block.
static void test_strip_ycc_matches_the_rgb_way() {
  static const int8_t dither[16] = {0, 4, 1, 5, -2, 2, -1, 3, 1, 5, 0, 4, -1, 3, -2, 2};
  static uint16_t fast[16 * 16], plain[16 * 16];
  static uint8_t rgb[16 * 16 * 3];
  static int16_t ycc[6 * 64];
  static Tones t = {};
  Strip a = {fast, 16, 16, 0}, b = {plain, 16, 16, 0};
  const auto cut = [](int v) { return static_cast<uint8_t>(v < 0 ? 0 : v > 255 ? 255 : v); };
  const uint8_t lights[] = {255, kWarnLight, kFlashLight, 40};
  for (int n = 0; n < 512; ++n) {  // every mix of 8 steps of Cb and of Cr in one block, with Y from under black to over white
    for (int i = 0; i < 4 * 64; ++i) ycc[i] = static_cast<int16_t>((i * 37 + n * 11) % 300 - 22);
    for (int i = 0; i < 64; ++i) ycc[4 * 64 + i] = static_cast<int16_t>((i % 8) * 36 + n % 5), ycc[5 * 64 + i] = static_cast<int16_t>((i / 8) * 36 + n % 3);
    for (int y = 0; y < 16; ++y) for (int x = 0; x < 16; ++x) {
      const int c = (y / 2) * 8 + x / 2, u = ycc[4 * 64 + c] - 128, v = ycc[5 * 64 + c] - 128;
      const int l = ycc[((y / 8) * 2 + x / 8) * 64 + (y % 8) * 8 + x % 8] + dither[(y & 3) * 4 + (x & 3)];
      uint8_t* p = rgb + (y * 16 + x) * 3;
      p[0] = cut(l + (358 * v >> 8)), p[1] = cut(l - ((88 * u + 182 * v) >> 8)), p[2] = cut(l + (453 * u >> 8));
    }
    const uint8_t light = lights[n % 4];
    const bool swap = n & 4, amber = n & 8;
    tones_set(t, light, swap);
    strip_ycc(a, t, ycc, 0, 0, amber);
    strip_block(b, rgb, 0, 0, 16, 16, light, swap, amber);
    TEST_ASSERT_EQUAL_HEX16_ARRAY(plain, fast, 16 * 16);
  }
}

static void test_strip_ycc_survives_broken_data() {
  static uint16_t px[16 * 16];
  static int16_t ycc[6 * 64];
  static Tones t = {};
  Strip s = {px, 16, 16, 0};
  tones_set(t, 255, false);
  for (int i = 0; i < 6 * 64; ++i) ycc[i] = i & 1 ? 32767 : -32768;
  strip_ycc(s, t, ycc, 0, 0, false);
  strip_ycc(s, t, ycc, 0, 0, true);
  TEST_ASSERT_EQUAL_HEX16(0, px[0]);  // far under black
}

// A big mask takes a shortcut for its full step. One line at a time it does not, and the colors must be the same.
static void test_strip_mask_is_the_same_big_or_small() {
  static uint16_t big[40 * 20], small[40 * 20];
  static uint8_t bits[20 * 20];
  for (int i = 0; i < 20 * 20; ++i) bits[i] = i % 7 == 0 ? 0x3F : i % 11 == 0 ? 0xF0 : i % 13 == 0 ? 0 : 0xFF;
  for (int i = 0; i < 40 * 20; ++i) big[i] = small[i] = static_cast<uint16_t>(i * 2477);
  Strip a = {big, 40, 20, 0};
  strip_mask(a, bits, -3, 0, 40, 20, 0x30A0F0, 190, true);
  for (int y = 0; y < 20; ++y) {
    Strip b = {small + y * 40, 40, 1, y};
    strip_mask(b, bits, -3, 0, 40, 20, 0x30A0F0, 190, true);
  }
  TEST_ASSERT_EQUAL_HEX16_ARRAY(small, big, 40 * 20);
}

static void test_strip_mask_blends_across_two_strips() {
  uint16_t px[3 * 2] = {};
  const uint8_t bits[3] = {0x0F, 0xF0, 0x0F};                      // 2 wide, 3 high: the left pixel, the right one, the left one
  chaka::Strip s = {px, 3, 2, 0};
  strip_mask(s, bits, 1, 1, 2, 3, 0xFFFFFF, 255, false);           // only its first line fits
  TEST_ASSERT_EQUAL_HEX16(0xFFFF, px[4]);
  TEST_ASSERT_EQUAL_HEX16(0, px[5]);
  s.top = 2;
  strip_fill(s, 0);
  strip_mask(s, bits, 1, 1, 2, 3, 0xFFFFFF, 255, false);           // and here the other two
  TEST_ASSERT_EQUAL_HEX16(0xFFFF, px[2]);
  TEST_ASSERT_EQUAL_HEX16(0xFFFF, px[4]);
  TEST_ASSERT_EQUAL_HEX16(0, px[1]);
  strip_fill(s, 0);
  strip_mask(s, bits, 1, 1, 2, 3, 0xFFFFFF, 0, false);
  TEST_ASSERT_EQUAL_HEX16(0, px[2]);                               // opacity 0 leaves the picture alone
}

static void test_pacer_skips_late_frames() {
  chaka::FramePacer p(25);                                         // 40 ms each
  p.restart(1000);
  TEST_ASSERT_EQUAL(1, p.due(1000));
  TEST_ASSERT_EQUAL(0, p.due(40999));
  TEST_ASSERT_EQUAL(1, p.wait_us(40999));
  TEST_ASSERT_EQUAL(1, p.due(41000));
  TEST_ASSERT_EQUAL(3, p.due(170000));                             // two periods were lost
  TEST_ASSERT_EQUAL(1, p.due(5000000));                            // a long stall: go on from here
  TEST_ASSERT_EQUAL(1, p.due(5040000));
  chaka::FramePacer q(24);                                         // a period that is not a whole number of us
  q.restart(0);
  uint32_t n = 0;
  for (uint64_t t = 0; t < 10000000; t += 1000) n += q.due(t);
  TEST_ASSERT_EQUAL(240, n);
}

static void test_the_picture_waits_for_a_sound_but_the_words_do_not() {
  chaka::Shot shown;
  shown.word = true;
  shown.caption = kAuto.caption;
  TEST_ASSERT_TRUE(chaka::may_wait(shown, kAuto));
  TEST_ASSERT_FALSE(chaka::may_wait(shown, kStop));
  TEST_ASSERT_FALSE(chaka::may_wait(shown, ClipInput()));  // the guard went silent
  shown.word = false;                                     // the intro says nothing that could be old, but it covers the words
  TEST_ASSERT_FALSE(chaka::may_wait(shown, kStop));
}

// Without clips to play, the box still says who drives and why.
static void test_without_the_clips_the_words_stay() {
  ClipInput lost;
  lost.can_up = lost.wifi_up = true;
  name_cause(lost, true);
  const struct { ClipInput in; Caption says; } cases[] = {{kAuto, Caption::PathClear}, {kStop, Caption::ObstacleAhead}, {kButton, Caption::YouAreDriving},
                                                          {kFault, Caption::SensorsDisagree}, {lost, Caption::QnxLost}};
  Shot before;
  for (const auto& c : cases) {
    const Shot s = text_shot(c.in);
    TEST_ASSERT_EQUAL(0, s.light);  // black: nothing of a pack is read
    TEST_ASSERT_TRUE(s.word);
    TEST_ASSERT_EQUAL(c.says, s.caption);
    TEST_ASSERT_FALSE(s == before);               // new words are painted
    TEST_ASSERT_TRUE(s == text_shot(c.in));       // the same ones are not painted again
    TEST_ASSERT_TRUE(may_wait(s, c.in));          // so they leave a sound alone
    if (before.word) TEST_ASSERT_FALSE(may_wait(before, c.in));
    before = s;
  }
}

// One frame that cannot be read does not take the car away; a flash that is gone does, and for good.
static void test_one_bad_frame_does_not_stop_the_clips() {
  Shot frame, black;
  black.light = 0;
  ClipHealth fade;
  for (int i = 0; i < 5; ++i) fade.painted(frame, false);  // a fade that starts on the bad frame
  TEST_ASSERT_TRUE(fade.good());
  ClipHealth once;
  for (int i = 0; i < 50; ++i) {  // the same bad frame, every time the clip goes round
    once.painted(frame, false);
    ++frame.frame;
    once.painted(frame, false);
    TEST_ASSERT_TRUE(once.good());  // two in a row pass too
    ++frame.frame;
    once.painted(frame, true);
  }
  ClipHealth gone;
  for (int i = 1; i <= kBadReadsToStop; ++i) {
    TEST_ASSERT_TRUE(gone.good());
    gone.painted(black, true);  // the blackout between two clips reads nothing: it does not count as a good frame
    ++frame.frame;
    gone.painted(frame, false);
  }
  TEST_ASSERT_FALSE(gone.good());
  for (int i = 0; i < 300; ++i) ++frame.frame, gone.painted(frame, false);  // the count does not wrap
  TEST_ASSERT_FALSE(gone.good());
}

// The icons keep one rule: steady is connected, anything that moves is waiting or down.
static void test_link_icons_move_only_while_a_link_is_down() {
  static TestPack t;
  ClipPack p;
  p.open(t.bytes, t.len);
  ClipPlayer player(p);
  player.skip_intro();
  ClipInput in = kAuto;
  for (int i = 0; i < 200; ++i) {
    const Shot s = player.next(in);
    TEST_ASSERT_EQUAL(255, s.can);
    TEST_ASSERT_EQUAL(kWifiPieces, s.wifi);
    TEST_ASSERT_EQUAL(255, s.qnx);
  }
  in.qnx_up = false;
  int lit = 0, changes = 0;
  uint8_t last = player.next(in).qnx;
  for (int i = 0; i < 240; ++i) {  // ten seconds, with whatever blackout the scene takes
    const Shot s = player.next(in);
    TEST_ASSERT_EQUAL(255, s.can);
    TEST_ASSERT_EQUAL(kWifiPieces, s.wifi);
    TEST_ASSERT_TRUE(s.qnx == 255 || s.qnx == kIconDim);
    lit += s.qnx == 255;
    changes += s.qnx != last;
    last = s.qnx;
  }
  TEST_ASSERT_EQUAL(120, lit);     // half of each second
  TEST_ASSERT_EQUAL(20, changes);  // on and off once per second
}

static void test_wifi_fills_from_the_dot_up() {
  static TestPack t;
  ClipPack p;
  p.open(t.bytes, t.len);
  ClipPlayer player(p);
  player.skip_intro();
  const ClipInput in;  // nothing answers
  for (int i = 0; i < 128; ++i) {
    const Shot s = player.next(in);
    TEST_ASSERT_EQUAL(1 + i / 8 % 4, s.wifi);  // a third of a second per piece, and the dot never goes off
    TEST_ASSERT_EQUAL(s.can, s.qnx);           // the other two blink together
  }
}

// The intro plays clean. The clock of the icons still runs, so they come in at their place.
static void test_the_intro_has_no_icons() {
  static TestPack t;
  ClipPack p;
  p.open(t.bytes, t.len);
  ClipInput linked;
  linked.can_up = linked.wifi_up = linked.qnx_up = true;
  for (const ClipInput& in : {ClipInput(), linked}) {
    ClipPlayer player(p);
    const int n = p.count(ClipId::Intro);
    for (int i = 0; i < n; ++i) {
      const Shot s = player.next(in);
      TEST_ASSERT_TRUE(s.clip == ClipId::Intro && s.can == 0 && s.wifi == 0 && s.qnx == 0);
    }
    const Shot s = player.next(in);
    TEST_ASSERT_EQUAL(255, s.can);
    TEST_ASSERT_EQUAL(255, s.qnx);
    TEST_ASSERT_EQUAL(in.wifi_up ? kWifiPieces : 1 + n / 8 % 4, s.wifi);
  }
}

static void test_a_still_picture_is_drawn_again_for_an_icon() {
  const chaka::Shot a;
  chaka::Shot b = a;
  TEST_ASSERT_TRUE(a == b);
  b.can = kIconDim;
  TEST_ASSERT_FALSE(a == b);
  b = a, b.wifi = 1;
  TEST_ASSERT_FALSE(a == b);
  b = a, b.qnx = kIconDim;
  TEST_ASSERT_FALSE(a == b);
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
  RUN_TEST(test_car_status_layout);
  RUN_TEST(test_takeover_frames_refuse_bad_input);
  RUN_TEST(test_the_bytes_of_the_warning);
  RUN_TEST(test_undelivered_auto_is_not_shown);
  RUN_TEST(test_knobs);
  RUN_TEST(test_sensor_readings);
  RUN_TEST(test_an_echo_is_timed_by_its_edges);
  RUN_TEST(test_typed_distances);
  RUN_TEST(test_sources);
  RUN_TEST(test_one_press_is_always_enough);
  RUN_TEST(test_give_back_does_not_stay);
  RUN_TEST(test_take_stays_until_qnx_says_driver);
  RUN_TEST(test_second_press_takes_the_car_again);
  RUN_TEST(test_a_press_qnx_could_not_obey_is_not_undone);
  RUN_TEST(test_lost_decisions_ask_for_the_driver);
  RUN_TEST(test_a_press_is_told_from_a_loss);
  RUN_TEST(test_an_old_reading_is_a_missing_sensor);
  RUN_TEST(test_press_needs_to_hold);
  RUN_TEST(test_loose_button_counts_once);
  RUN_TEST(test_motors_start_stopped);
  RUN_TEST(test_motors_wait_for_the_driver_after_a_reset);
  RUN_TEST(test_stop_cuts_the_motors);
  RUN_TEST(test_the_car_drives_while_qnx_warns);
  RUN_TEST(test_an_obstacle_cuts_at_once);
  RUN_TEST(test_the_board_stops_by_itself);
  RUN_TEST(test_a_late_frame_moves_nothing);
  RUN_TEST(test_each_side_keeps_its_speed);
  RUN_TEST(test_motors_stop_on_silence);
  RUN_TEST(test_the_board_ends_a_warning_that_never_ends);
  RUN_TEST(test_a_loop_that_was_held_up_starts_no_gentle_stop);
  RUN_TEST(test_only_a_decision_that_knows_the_obstacle_moves_the_car);
  RUN_TEST(test_a_late_stop_does_not_make_a_late_auto_new);
  RUN_TEST(test_a_guard_that_starts_again_is_heard);
  RUN_TEST(test_lost_decisions_need_the_driver);
  RUN_TEST(test_one_press_at_power_on);
  RUN_TEST(test_motors_need_a_living_sender);
  RUN_TEST(test_the_button_counts_without_qnx);
  RUN_TEST(test_silenced_car_does_not_move);
  RUN_TEST(test_wheel_test_ends_by_itself);
  RUN_TEST(test_wheel_test_is_gone_once_qnx_speaks);
  RUN_TEST(test_speed_has_a_limit);
  RUN_TEST(test_announce_takeover);
  RUN_TEST(test_the_names_of_the_states);
  RUN_TEST(test_the_voice_says_what_the_screen_says);
  RUN_TEST(test_announce_debounce);
  RUN_TEST(test_the_warning_sounds_until_it_ends);
  RUN_TEST(test_it_insists_until_a_person_answers);
  RUN_TEST(test_a_severe_failure_insists);
  RUN_TEST(test_the_alarm_stays_quiet_when_a_person_drives);
  RUN_TEST(test_the_car_that_asks_by_itself_is_no_person);
  RUN_TEST(test_a_press_before_a_failure_is_no_answer);
  RUN_TEST(test_the_box_shows_what_the_car_knows);
  RUN_TEST(test_a_button_does_not_silence_the_warning);
  RUN_TEST(test_two_tones_never_run_together);
  RUN_TEST(test_waiting_never_sounds_like_acting);
  RUN_TEST(test_the_tones_of_before_stay);
  RUN_TEST(test_a_note_starts_and_ends_in_silence);
  RUN_TEST(test_each_alarm_and_state_has_its_sound_and_phrase);
  RUN_TEST(test_every_sound_is_found_by_its_name);
  RUN_TEST(test_the_pieces_of_the_animation_have_their_notes);
  RUN_TEST(test_waiting_sounds_once_and_each_link_higher);
  RUN_TEST(test_an_alarm_silences_the_start);
  RUN_TEST(test_a_lost_link_calls_with_its_own_sound);
  RUN_TEST(test_the_phrase_follows_the_first_tone_alone);
  RUN_TEST(test_clip_pack_reads_frames);
  RUN_TEST(test_clip_pack_refuses_damage);
  RUN_TEST(test_intro_never_stops);
  RUN_TEST(test_the_cause_names_the_missing_link);
  RUN_TEST(test_waiting_is_driver_and_losing_is_unsure);
  RUN_TEST(test_a_fresh_decision_keeps_its_own_cause);
  RUN_TEST(test_the_box_says_a_sensor_is_missing_while_the_person_drives);
  RUN_TEST(test_the_words_wait_for_the_end_of_the_intro);
  RUN_TEST(test_clip_routes);
  RUN_TEST(test_auto_is_left_within_half_a_second);
  RUN_TEST(test_blackout_when_there_is_no_clip);
  RUN_TEST(test_long_clip_is_cut_when_the_decision_changes);
  RUN_TEST(test_the_end_of_a_warning_names_who_answered);
  RUN_TEST(test_stale_decision_is_never_shown);
  RUN_TEST(test_the_warning_has_its_word_and_its_cause);
  RUN_TEST(test_the_warning_counts_down);
  RUN_TEST(test_the_warning_never_looks_like_auto);
  RUN_TEST(test_any_decision_ends_the_intro);
  RUN_TEST(test_the_pulse_of_the_warning);
  RUN_TEST(test_without_a_decision_the_box_is_unsure);
  RUN_TEST(test_strip_packs_and_clips_a_block);
  RUN_TEST(test_strip_paints_green_as_amber);
  RUN_TEST(test_strip_ycc_matches_the_rgb_way);
  RUN_TEST(test_strip_ycc_survives_broken_data);
  RUN_TEST(test_strip_mask_is_the_same_big_or_small);
  RUN_TEST(test_strip_mask_blends_across_two_strips);
  RUN_TEST(test_pacer_skips_late_frames);
  RUN_TEST(test_the_picture_waits_for_a_sound_but_the_words_do_not);
  RUN_TEST(test_without_the_clips_the_words_stay);
  RUN_TEST(test_one_bad_frame_does_not_stop_the_clips);
  RUN_TEST(test_link_icons_move_only_while_a_link_is_down);
  RUN_TEST(test_wifi_fills_from_the_dot_up);
  RUN_TEST(test_the_intro_has_no_icons);
  RUN_TEST(test_a_still_picture_is_drawn_again_for_an_icon);
  manual_tests::run_manual_tests();
  return UNITY_END();
}
