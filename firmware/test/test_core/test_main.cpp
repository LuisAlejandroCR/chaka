// test_main.cpp: host unit tests of lib/chaka_core (wire format, frames of both demos, bench inputs, announced state). Run: pio test -e native
#include <string.h>

#include <unity.h>

#include "announce.h"
#include "car_inputs.h"
#include "demo_frames.h"
#include "chaka_wire.h"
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

static void test_driver_button() {
  TEST_ASSERT_EQUAL(DriverRequest::Take, next_request(DriverRequest::None, false));
  TEST_ASSERT_EQUAL(DriverRequest::GiveBack, next_request(DriverRequest::Take, true));
  // Given back a moment ago and pressed again: take, even if the guard's last answer still says driver.
  TEST_ASSERT_EQUAL(DriverRequest::Take, next_request(DriverRequest::GiveBack, true));
  // The bench restarted while the driver had the control: one press is enough to give it back.
  TEST_ASSERT_EQUAL(DriverRequest::GiveBack, next_request(DriverRequest::None, true));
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
  RUN_TEST(test_driver_button);
  RUN_TEST(test_announce_takeover);
  RUN_TEST(test_announce_debounce);
  return UNITY_END();
}
