// manual_tests.h: driving by hand from the phone, row by row: ManualDrive with MotorRule, and the messages of the phone.
// Included by test_main.cpp, which runs run_manual_tests(). The rows are those of the table in manual_drive.h.
#pragma once

#include <unity.h>

#include <stdio.h>
#include <string.h>

#include <initializer_list>

#include "manual_drive.h"
#include "motor_rule.h"
#include "remote_link.h"

namespace manual_tests {

using namespace chaka;

// The car on the bench, in steps of 1 ms: its sensors, QNX every 200 ms and a phone that sends 20 messages per second.
struct HandCar {
  MotorRule autopilot;
  DriverRequests requests;
  ManualDrive manual;
  Controls phone;
  Turning wheels;
  TakeoverDecision qnx;
  Distance laser{900, true}, ultrasonic{900, true};
  bool phone_talks = true, qnx_talks = true;
  bool phone_is_late = false;  // its messages were sent before it knew of the last cut
  uint32_t now = 5000;
  int takes = 0;  // how many times a hand on the controls took the car

  HandCar() {
    qnx.reason = TakeoverReason::DriverTook;
    run(400);
  }
  void run(uint32_t ms) {
    for (const uint32_t end = now + ms; now != end;) step();
  }
  void step() {
    ++now;
    if (now % 20 == 0) autopilot.sees(laser, ultrasonic);
    if (qnx_talks && now % 200 == 0) {
      // QNX obeys what the car asks for, in the next decision.
      const DriverRequest asked = requests.now(qnx.decision == Takeover::Driver, autopilot.decisions_lost(), now);
      if (asked == DriverRequest::Take) says(Takeover::Driver, TakeoverReason::DriverTook);
      ++qnx.counter;
      autopilot.decision(qnx, now);
    }
    if (phone_talks && now % 50 == 0) {
      if (!phone_is_late) phone.cuts_seen = manual.cuts();  // the car says it ten times per second
      manual.controls(phone, now);
    }
    if (manual.takes_the_car(autopilot, qnx, now)) {
      autopilot.driver(DriverRequest::Take);
      if (requests.take(now)) ++takes;
    }
    wheels = manual.update(autopilot, now);
  }
  void says(Takeover d, TakeoverReason why) { qnx.decision = d, qnx.reason = why; }
  // A person handed the car over, and QNX lets the autopilot drive.
  void drive_alone() {
    autopilot.driver(DriverRequest::GiveBack);
    says(Takeover::Auto, TakeoverReason::PathClear);
    run(400);
    TEST_ASSERT_EQUAL(MotorState::Running, manual.state());
  }
  bool still() const { return wheels.left == 0 && wheels.right == 0; }
  bool is(int left, int right) const { return wheels.left == left && wheels.right == right; }
  // With the brake, once the car stands still, as a person does it.
  void put_in(Gear g) {
    phone = Controls{};
    phone.brake = true;
    run(500);
    TEST_ASSERT_TRUE(manual.shift(g, now));
    phone.brake = false;
    run(100);
  }
  void throttle(int pct, int steering = 0, int level = 1) {
    phone = Controls{};
    phone.throttle = static_cast<uint8_t>(pct), phone.steering = static_cast<int8_t>(steering);
    phone.level = static_cast<uint8_t>(level), phone.touched = pct != 0 || steering != 0;
    run(60);
  }
};

void test_row_1_it_starts_in_p_and_never_by_itself() {
  HandCar c;
  TEST_ASSERT_EQUAL(Gear::P, c.manual.gear());
  TEST_ASSERT_TRUE(c.still() && c.wheels.held);
  c.throttle(100, 50, 3);  // the throttle does nothing in P
  c.run(3000);
  TEST_ASSERT_TRUE(c.still() && c.wheels.held);

  HandCar no_phone;  // nothing ever comes from a phone, with QNX or without it
  no_phone.phone_talks = false;
  for (const bool qnx : {true, false}) {
    no_phone.qnx_talks = qnx;
    no_phone.run(3000);
    TEST_ASSERT_TRUE(no_phone.still() && no_phone.manual.gear() == Gear::P);
  }
}

void test_row_2_the_throttle_drives_in_driver_and_in_unsure() {
  for (const bool qnx : {true, false}) {
    HandCar c;
    c.qnx_talks = qnx;
    c.run(1000);
    c.put_in(Gear::D);
    c.throttle(100);
    TEST_ASSERT_TRUE(c.is(kLevelMaxPct[0], kLevelMaxPct[0]));
    TEST_ASSERT_EQUAL(MotorState::ByHand, c.manual.state());
    c.throttle(50);
    c.run(1000);
    TEST_ASSERT_TRUE(c.is(kLevelMaxPct[0] / 2, kLevelMaxPct[0] / 2));
    c.run(60000);  // for as long as it is pressed
    TEST_ASSERT_TRUE(c.is(kLevelMaxPct[0] / 2, kLevelMaxPct[0] / 2));
    c.put_in(Gear::R);
    c.throttle(50);
    TEST_ASSERT_TRUE(c.is(-kLevelMaxPct[0] / 2, -kLevelMaxPct[0] / 2));
    c.put_in(Gear::N);  // loose wheels: the car can be pushed by hand
    c.throttle(100);
    TEST_ASSERT_TRUE(c.still() && !c.wheels.held);
    TEST_ASSERT_EQUAL_INT(0, c.takes);  // the car was already theirs
  }
}

void test_the_wheel_shares_the_power_between_the_sides() {
  HandCar c;
  c.put_in(Gear::D);
  c.throttle(100, -50);  // left: the left side turns slower
  TEST_ASSERT_TRUE(c.is(kLevelMaxPct[0] / 2, kLevelMaxPct[0]));
  c.throttle(100, 50);
  TEST_ASSERT_TRUE(c.is(kLevelMaxPct[0], kLevelMaxPct[0] / 2));
  c.throttle(100, -100);
  TEST_ASSERT_TRUE(c.is(0, kLevelMaxPct[0]));
  c.throttle(0, 100);  // and with no throttle it moves nothing
  c.run(2000);
  TEST_ASSERT_TRUE(c.still());
}

void test_nobody_goes_over_the_limit() {
  TEST_ASSERT_EQUAL_UINT8(kSpeedMaxPct, kLevelMaxPct[kLevels - 1]);
  for (const Gear g : {Gear::D, Gear::R}) {
    HandCar c;
    c.put_in(g);
    for (const int level : {0, 1, 2, 3, 4, 255}) {  // a level that does not exist is the nearest one
      for (const int throttle : {1, 50, 100, 101, 255}) {
        for (const int steering : {-128, -100, -33, 0, 33, 100, 127}) {
          c.throttle(throttle, steering, level);
          const int limit = kLevelMaxPct[level < 1 ? 0 : level > kLevels ? kLevels - 1 : level - 1];
          const int left = g == Gear::D ? c.wheels.left : -c.wheels.left;
          const int right = g == Gear::D ? c.wheels.right : -c.wheels.right;
          TEST_ASSERT_TRUE(left >= 0 && left <= kSpeedMaxPct && right >= 0 && right <= kSpeedMaxPct);
          c.run(1500);  // from a higher level it comes down gently
          TEST_ASSERT_TRUE(c.wheels.any());
          TEST_ASSERT_LESS_OR_EQUAL_INT(limit, g == Gear::D ? c.wheels.left : -c.wheels.left);
          TEST_ASSERT_LESS_OR_EQUAL_INT(limit, g == Gear::D ? c.wheels.right : -c.wheels.right);
        }
      }
    }
  }
}

void test_row_3_a_released_throttle_slows_down_gently() {
  HandCar c;
  c.put_in(Gear::D);
  c.throttle(100, 0, 3);
  TEST_ASSERT_TRUE(c.is(80, 80));
  c.phone.throttle = 0;
  while (c.wheels.left == 80) c.step();
  const uint32_t since = c.now;
  int before = 80;
  while (c.wheels.any()) {
    TEST_ASSERT_TRUE(c.wheels.left == before || c.wheels.left == before - 1);  // in a straight line, with no jump
    before = c.wheels.left;
    c.step();
  }
  TEST_ASSERT_UINT32_WITHIN(60, kSlowDownMs, c.now - since);
  TEST_ASSERT_TRUE(c.wheels.held);
  c.run(5000);
  TEST_ASSERT_TRUE(c.still());
}

void test_row_4_the_brake_always_cuts_at_once() {
  for (const int steering : {-100, 0, 40}) {
    HandCar c;
    c.put_in(Gear::D);
    c.throttle(100, steering, 3);
    TEST_ASSERT_TRUE(c.wheels.any());
    c.phone.brake = true;  // with the throttle still pressed: the brake wins
    while (c.now % 50 != 0 || !c.still()) {
      TEST_ASSERT_LESS_THAN_UINT32(5400 + 1100 + 61, c.now);  // in the very message that brings it
      c.step();
    }
    TEST_ASSERT_TRUE(c.wheels.held);
    c.run(1000);
    TEST_ASSERT_TRUE(c.still());
  }
  HandCar c;  // also the gentle stop of the autopilot, after the button on the car
  c.drive_alone();
  c.autopilot.driver(DriverRequest::Take);
  c.says(Takeover::Driver, TakeoverReason::DriverTook);
  c.run(300);
  TEST_ASSERT_EQUAL(MotorState::SlowingDown, c.manual.state());
  c.phone.brake = true;
  c.run(51);
  TEST_ASSERT_TRUE(c.still() && c.wheels.held);
  c.phone.brake = false;
  c.run(100);
  TEST_ASSERT_TRUE(c.still());  // and it does not go on slowing down from where it was
}

void test_row_5_a_hand_on_the_controls_takes_the_car() {
  Controls brake, throttle, wheel, resting;
  brake.brake = true;
  throttle.throttle = 100;
  wheel.steering = 20;
  resting.touched = true;  // a finger on the wheel that does not turn it yet
  for (const Takeover who : {Takeover::Auto, Takeover::TakeOver, Takeover::Stop}) {
    for (const Controls& hand : {brake, throttle, wheel, resting}) {
      HandCar c;
      c.run(2000);  // a phone that nobody touches takes nothing
      c.drive_alone();
      c.says(who, TakeoverReason::SensorMissing);
      c.run(2000);
      TEST_ASSERT_EQUAL_INT(0, c.takes);
      TEST_ASSERT_EQUAL(Gear::D, c.manual.gear());  // the lever went to D by itself
      c.phone = hand;
      for (int ms = 0; ms < 50; ++ms) {
        c.step();
        if (hand.brake) TEST_ASSERT_NOT_EQUAL(MotorState::SlowingDown, c.manual.state());  // at once, and it says so
      }
      TEST_ASSERT_EQUAL_INT(1, c.takes);
      if (hand.brake) TEST_ASSERT_TRUE(c.still());
      c.run(250);  // QNX heard it
      TEST_ASSERT_EQUAL(Takeover::Driver, c.qnx.decision);
      c.run(2000);
      TEST_ASSERT_EQUAL_INT(1, c.takes);
      if (hand.throttle) TEST_ASSERT_TRUE(c.is(kLevelMaxPct[0], kLevelMaxPct[0]));
      else TEST_ASSERT_TRUE(c.still());
      c.phone = Controls{};
      c.run(5000);
      TEST_ASSERT_TRUE(c.still());  // and it stays theirs
      TEST_ASSERT_EQUAL(Takeover::Driver, c.qnx.decision);
    }
  }
}

void test_the_throttle_goes_on_from_the_speed_of_the_autopilot() {
  HandCar c;
  c.autopilot.set_speed(60, 60);
  c.drive_alone();
  c.phone.throttle = 50;  // 20 %, while the car goes at 60 %
  c.run(60);
  TEST_ASSERT_INT_WITHIN(4, 58, c.wheels.left);
  c.run(1500);
  TEST_ASSERT_TRUE(c.is(20, 20));
}

void test_a_hand_also_answers_what_nobody_answered() {
  HandCar c;
  c.drive_alone();
  c.says(Takeover::Driver, TakeoverReason::NobodyTook);
  c.run(3000);
  TEST_ASSERT_TRUE(c.still() && c.autopilot.hazard());
  c.phone.touched = true;
  c.run(300);
  TEST_ASSERT_EQUAL_INT(1, c.takes);
  TEST_ASSERT_EQUAL(TakeoverReason::DriverTook, c.qnx.reason);
  TEST_ASSERT_FALSE(c.autopilot.hazard());

  HandCar alone;  // QNX is gone and the car stopped by itself with its hazard lights on
  alone.drive_alone();
  alone.qnx_talks = false;
  alone.run(5000);
  TEST_ASSERT_TRUE(alone.still() && alone.autopilot.hazard());
  alone.phone.touched = true;
  alone.run(60);
  TEST_ASSERT_FALSE(alone.autopilot.hazard());
}

void test_row_6_a_lost_phone_stops_the_car() {
  for (const Gear g : {Gear::D, Gear::R}) {
    HandCar c;
    c.put_in(g);
    c.throttle(100, 10, 3);
    TEST_ASSERT_TRUE(c.wheels.any());
    while (c.now % 50 != 0) c.step();  // the last message
    c.phone_talks = false;
    const uint32_t last = c.now;
    c.run(kRemoteLostMs - 1);
    TEST_ASSERT_TRUE(c.wheels.any());
    c.step();
    TEST_ASSERT_TRUE(c.still() && c.wheels.held);
    TEST_ASSERT_EQUAL(Gear::P, c.manual.gear());
    TEST_ASSERT_LESS_THAN_UINT32(500, c.now - last);
    c.run(10000);
    TEST_ASSERT_TRUE(c.still());
    c.phone_talks = true;  // it comes back with the throttle still pressed: gear P
    c.run(2000);
    TEST_ASSERT_TRUE(c.still() && c.manual.gear() == Gear::P);
  }
  HandCar c;  // a phone that says goodbye is lost at once
  c.put_in(Gear::D);
  c.throttle(100);
  c.manual.lost();
  c.phone_talks = false;
  c.step();
  TEST_ASSERT_TRUE(c.still() && c.manual.gear() == Gear::P);
}

void test_a_lost_phone_does_not_touch_the_autopilot() {
  HandCar c;
  c.drive_alone();
  c.phone_talks = false;
  c.run(3000);
  TEST_ASSERT_EQUAL(MotorState::Running, c.manual.state());
  TEST_ASSERT_TRUE(c.is(kSpeedStartPct, kSpeedStartPct) && c.manual.gear() == Gear::D);
  c.autopilot.driver(DriverRequest::Take);  // the button on the car: the same gentle stop as always
  c.says(Takeover::Driver, TakeoverReason::DriverTook);
  c.run(700);
  TEST_ASSERT_EQUAL(MotorState::SlowingDown, c.manual.state());
  TEST_ASSERT_INT_WITHIN(3, kSpeedStartPct / 2, c.wheels.left);
  TEST_ASSERT_EQUAL(Gear::P, c.manual.gear());
  c.run(1000);
  TEST_ASSERT_TRUE(c.still());
}

void test_row_7_an_obstacle_cuts_forward_and_lets_r_out() {
  for (const bool by_laser : {true, false}) {
    HandCar c;
    c.put_in(Gear::D);
    c.throttle(100, 0, 3);
    (by_laser ? c.laser : c.ultrasonic).mm = kObstacleMm - 1;
    c.run(21);  // one look of the sensors
    TEST_ASSERT_TRUE(c.still() && c.wheels.held);
    TEST_ASSERT_EQUAL(MotorState::Obstacle, c.manual.state());
    TEST_ASSERT_TRUE(c.manual.blocked());
    c.run(3000);
    TEST_ASSERT_TRUE(c.still());
    c.laser.mm = c.ultrasonic.mm = 900;  // it goes away and the throttle is still pressed: no jump forward
    c.run(3000);
    TEST_ASSERT_TRUE(c.still());
    c.throttle(0);
    c.throttle(50);
    TEST_ASSERT_TRUE(c.is(20, 20));

    (by_laser ? c.laser : c.ultrasonic).mm = 100;
    c.run(100);
    TEST_ASSERT_TRUE(c.still());
    c.put_in(Gear::R);
    TEST_ASSERT_FALSE(c.manual.blocked());
    c.throttle(50);
    TEST_ASSERT_TRUE(c.is(-20, -20));
    c.run(3000);
    TEST_ASSERT_TRUE(c.is(-20, -20));
    c.put_in(Gear::D);
    c.throttle(1);
    TEST_ASSERT_TRUE(c.still());
  }
  HandCar blind;  // no sensor answers: the person watches the road
  blind.laser.valid = blind.ultrasonic.valid = false;
  blind.put_in(Gear::D);
  blind.throttle(50);
  TEST_ASSERT_TRUE(blind.is(20, 20));
}

void test_a_message_from_before_the_cut_does_not_move_the_car_forward() {
  for (const bool by_hand : {true, false}) {
    for (const int before : {0, 100}) {  // what the throttle was when the obstacle came
      HandCar c;
      if (by_hand) c.put_in(Gear::D);
      else c.drive_alone();
      c.phone.throttle = static_cast<uint8_t>(by_hand ? before : 0);
      c.run(100);
      c.phone_is_late = true;
      c.laser.mm = 100;
      c.run(40);
      c.laser.mm = 900;  // it was there for a moment only
      c.autopilot.driver(DriverRequest::Take);
      for (const int old : {100, 0, 100}) {  // sent before, pressed, released and pressed again: all of it late
        c.phone.throttle = static_cast<uint8_t>(old);
        c.run(200);
        TEST_ASSERT_TRUE(c.still());
      }
      c.phone_is_late = false;  // the phone knows, and the throttle is still pressed
      c.run(200);
      TEST_ASSERT_TRUE(c.still());
      c.phone.throttle = 0;
      c.run(100);
      c.phone.throttle = 100;
      c.run(100);
      TEST_ASSERT_TRUE(c.is(kLevelMaxPct[0], kLevelMaxPct[0]));
    }
  }
  HandCar c;  // backwards it does not matter
  c.put_in(Gear::R);
  c.phone_is_late = true;
  c.laser.mm = 100;
  c.run(40);
  c.phone.throttle = 100;
  c.run(100);
  TEST_ASSERT_TRUE(c.is(-kLevelMaxPct[0], -kLevelMaxPct[0]));
}

void test_gears_change_standing_still_with_the_brake() {
  HandCar c;
  for (const Gear g : {Gear::R, Gear::N, Gear::D}) TEST_ASSERT_FALSE(c.manual.shift(g, c.now));  // no brake
  c.put_in(Gear::D);
  c.throttle(100);
  for (const Gear g : {Gear::R, Gear::N, Gear::P}) TEST_ASSERT_FALSE(c.manual.shift(g, c.now));  // moving
  c.phone.brake = true;
  c.run(51);
  TEST_ASSERT_TRUE(c.still());
  TEST_ASSERT_FALSE(c.manual.shift(Gear::R, c.now));  // the power is cut, and the car still rolls for a moment
  c.run(kStandStillMs);
  TEST_ASSERT_EQUAL(Gear::D, c.manual.gear());  // what was refused is not kept for later
  TEST_ASSERT_TRUE(c.manual.shift(Gear::R, c.now));
  TEST_ASSERT_EQUAL(Gear::R, c.manual.gear());
  c.phone.brake = false;
  c.phone.throttle = 0;
  c.run(400);
  TEST_ASSERT_FALSE(c.manual.shift(Gear::D, c.now));  // still, and no brake
  c.phone.throttle = 100;
  c.run(100);
  c.phone.throttle = 0;  // slowing down gently is moving
  c.run(100);
  TEST_ASSERT_TRUE(c.wheels.any());
  TEST_ASSERT_FALSE(c.manual.shift(Gear::D, c.now));

  HandCar lost;  // a phone that is not there changes nothing
  lost.phone.brake = true;
  lost.run(500);
  lost.phone_talks = false;
  lost.run(kRemoteLostMs);
  TEST_ASSERT_FALSE(lost.manual.shift(Gear::D, lost.now));

  HandCar own;  // nor does a lever while the autopilot drives
  own.drive_alone();
  TEST_ASSERT_FALSE(own.manual.shift(Gear::P, own.now));
  TEST_ASSERT_EQUAL(Gear::D, own.manual.gear());
}

void test_row_8_the_phone_never_grants_auto() {
  // Whatever the phone sends, the autopilot gets the car only from a press, and a press goes through DriverRequests.
  HandCar c;
  c.says(Takeover::Auto, TakeoverReason::PathClear);
  c.run(1000);
  for (int n = 0; n < 300; ++n) {
    c.phone.throttle = static_cast<uint8_t>(n * 7 % 101);
    c.phone.steering = static_cast<int8_t>(n * 13 % 201 - 100);
    c.phone.brake = n % 5 == 0;
    c.phone.touched = n % 2 == 0;
    c.manual.shift(static_cast<Gear>(n % 4), c.now);
    c.run(37);
    TEST_ASSERT_NOT_EQUAL(MotorState::Running, c.manual.state());
    TEST_ASSERT_FALSE(c.autopilot.has_the_car());
  }
  TEST_ASSERT_EQUAL(Takeover::Driver, c.qnx.decision);  // QNX said AUTO to a car with a person at the controls
}

void test_a_silenced_car_does_not_move_by_hand() {
  HandCar c;
  c.put_in(Gear::D);
  c.throttle(100);
  c.autopilot.silence(true);
  c.step();
  TEST_ASSERT_TRUE(c.still() && c.wheels.held);
  c.run(1000);
  TEST_ASSERT_TRUE(c.still());

  HandCar own;  // the autopilot stops gently when the car goes silent, also with a phone connected
  own.drive_alone();
  own.autopilot.silence(true);
  own.run(700);
  TEST_ASSERT_EQUAL(MotorState::SlowingDown, own.manual.state());
  TEST_ASSERT_INT_WITHIN(3, kSpeedStartPct / 2, own.wheels.left);
  own.phone.throttle = 100;  // and a throttle does not bring it back
  own.run(1000);
  TEST_ASSERT_TRUE(own.still());
}

void test_phone_messages() {
  PhoneMessage m;
  TEST_ASSERT_TRUE(parse_phone("c 60 -35 0 1 2 255", m));
  TEST_ASSERT_EQUAL(PhoneMessage::Kind::Controls, m.kind);
  TEST_ASSERT_TRUE(m.controls.throttle == 60 && m.controls.steering == -35 && !m.controls.brake && m.controls.touched &&
                   m.controls.level == 2 && m.controls.cuts_seen == 255);
  TEST_ASSERT_TRUE(parse_phone("c 0 0 1 0 3 0", m) && m.controls.brake && !m.controls.touched);
  TEST_ASSERT_TRUE(parse_phone("g R", m) && m.kind == PhoneMessage::Kind::Shift && m.gear == Gear::R);
  TEST_ASSERT_TRUE(parse_phone("b", m) && m.kind == PhoneMessage::Kind::Button);
  TEST_ASSERT_TRUE(parse_phone("x", m) && m.kind == PhoneMessage::Kind::Goodbye);
  for (const char* bad : {"", "c", "c 60", "c 60 0 0 1", "c 101 0 0 0 1 0", "c -1 0 0 0 1 0", "c 0 101 0 0 1 0", "c 0 -101 0 0 1 0",
                          "c 0 0 2 0 1 0", "c 0 0 0 2 1 0", "c 0 0 0 0 0 0", "c 0 0 0 0 4 0", "c 0 0 0 0 1", "c 0 0 0 0 1 256", "c 0 0 0 0 1 -1", "c 0 0 0 0 1 0 9", "c 99999999999 0 0 0 1 0",
                          "g", "g X", "g RR", "g  R", "bb", "x ", "C 0 0 0 0 1", "c a 0 0 0 1 0"}) {
    m.kind = PhoneMessage::Kind::Button;
    TEST_ASSERT_FALSE_MESSAGE(parse_phone(bad, m), bad);
    TEST_ASSERT_EQUAL(PhoneMessage::Kind::Button, m.kind);  // and nothing was written
  }
}

void test_one_phone_drives_and_the_others_watch() {
  MotorRule autopilot;
  ManualDrive manual;
  Phones phones;
  const auto says = [&](int who, const char* text, uint32_t now) { return phones.message(who, text, now, manual); };
  TEST_ASSERT_EQUAL(Phones::kNobody, phones.driver());
  says(1, "c 0 0 1 1 1 0", 1000);
  TEST_ASSERT_EQUAL_INT(1, phones.driver());
  says(2, "c 0 0 0 0 1 0", 1010);  // the second one changes nothing: the brake of the first is still pressed
  says(2, "x", 1015);
  TEST_ASSERT_EQUAL_INT(1, phones.driver());
  manual.update(autopilot, 1020);
  TEST_ASSERT_EQUAL(PhoneAsks::Refused, says(2, "g D", 1020));
  TEST_ASSERT_EQUAL(PhoneAsks::Nothing, says(1, "g D", 1020));
  TEST_ASSERT_EQUAL(Gear::D, manual.gear());
  TEST_ASSERT_EQUAL(PhoneAsks::Nothing, says(2, "b", 1030));  // and its button is not a press
  TEST_ASSERT_EQUAL(PhoneAsks::Press, says(1, "b", 1030));
  TEST_ASSERT_EQUAL(PhoneAsks::Nothing, says(1, "rubbish", 1030));

  says(2, "c 100 0 0 1 1 0", 1025);  // it arrived a little before the last one of the first phone: it takes nothing
  TEST_ASSERT_EQUAL_INT(1, phones.driver());

  // A moment of silence stops the car and keeps the place; a long one gives it to the other phone, and that one finds P.
  says(2, "c 0 0 0 0 1 0", 1030 + kSeatMs - 1);
  TEST_ASSERT_EQUAL_INT(1, phones.driver());
  says(2, "c 0 0 1 1 1 0", 1030 + kSeatMs);
  TEST_ASSERT_EQUAL_INT(2, phones.driver());
  TEST_ASSERT_EQUAL(Gear::P, manual.gear());
  says(1, "c 100 0 0 1 1 0", 1031 + kSeatMs);
  TEST_ASSERT_EQUAL_INT(2, phones.driver());
  TEST_ASSERT_EQUAL(PhoneAsks::Nothing, says(2, "g D", 1031 + kSeatMs));

  phones.closed(1, manual);  // the one who watches leaves
  TEST_ASSERT_TRUE(phones.driver() == 2 && manual.gear() == Gear::D);
  phones.closed(2, manual);  // the one who drives leaves
  TEST_ASSERT_TRUE(phones.driver() == Phones::kNobody && manual.gear() == Gear::P);
  says(3, "c 0 0 1 1 1 0", 9000);
  TEST_ASSERT_EQUAL(PhoneAsks::Nothing, says(3, "g D", 9000));
  says(3, "x", 9001);  // goodbye: the page is hidden, locked or turned
  TEST_ASSERT_TRUE(phones.driver() == Phones::kNobody && manual.gear() == Gear::P);
}

void test_what_the_phone_shows() {
  HandCar c;
  char text[kViewSize];
  const auto shows = [&](bool fresh, const char* expected) {
    write_view(text, sizeof(text), car_view(c.qnx, fresh, true, c.manual));
    TEST_ASSERT_EQUAL_STRING(expected, text);
  };
  shows(true, "{\"s\":\"DRIVER\",\"w\":\"driver took over\",\"f\":\"\",\"t\":0,\"r\":0,\"g\":\"P\",\"m\":0,\"b\":1,\"k\":0}");
  c.qnx.still_wrong = TakeoverReason::SensorsDisagree;
  shows(true, "{\"s\":\"DRIVER\",\"w\":\"driver took over\",\"f\":\"sensors disagree\",\"t\":0,\"r\":0,\"g\":\"P\",\"m\":0,\"b\":0,\"k\":0}");
  shows(false, "{\"s\":\"UNSURE\",\"w\":\"no fresh decision\",\"f\":\"\",\"t\":0,\"r\":0,\"g\":\"P\",\"m\":0,\"b\":0,\"k\":0}");
  write_view(text, sizeof(text), car_view(c.qnx, false, false, c.manual));  // QNX never spoke: not a loss
  TEST_ASSERT_EQUAL_STRING("{\"s\":\"DRIVER\",\"w\":\"waiting for QNX\",\"f\":\"\",\"t\":0,\"r\":0,\"g\":\"P\",\"m\":0,\"b\":0,\"k\":0}", text);
  c.qnx = TakeoverDecision{};
  c.qnx.decision = Takeover::TakeOver, c.qnx.reason = TakeoverReason::SensorMissing;
  c.qnx.seconds_left = 6, c.qnx.raised = true;
  shows(true, "{\"s\":\"TAKEOVER\",\"w\":\"sensor missing\",\"f\":\"\",\"t\":6,\"r\":1,\"g\":\"P\",\"m\":0,\"b\":0,\"k\":0}");

  c.says(Takeover::Driver, TakeoverReason::DriverTook);  // by hand, in front of something: STOP, whatever QNX calls it
  c.put_in(Gear::D);
  c.laser.mm = 100;
  c.run(50);
  shows(true, "{\"s\":\"STOP\",\"w\":\"obstacle ahead\",\"f\":\"\",\"t\":0,\"r\":0,\"g\":\"D\",\"m\":0,\"b\":0,\"k\":1}");
  c.put_in(Gear::R);
  c.run(50);
  TEST_ASSERT_EQUAL_STRING("DRIVER", car_view(c.qnx, true, true, c.manual).state);
}

void test_the_password_is_easy_to_type() {
  static uint32_t seed;
  for (seed = 0; seed < 5000; ++seed) {
    char password[kPasswordSize];
    make_password(password, [] { return seed = seed * 1103515245u + 12345u; });
    TEST_ASSERT_EQUAL_UINT32(10, strlen(password));  // WPA2 needs 8 or more
    TEST_ASSERT_NULL(strpbrk(password, "ilo01"));
    for (const char* p = password; *p; ++p) TEST_ASSERT_TRUE((*p >= 'a' && *p <= 'z') || (*p >= '2' && *p <= '9'));
  }
}

void run_manual_tests() {
  RUN_TEST(test_row_1_it_starts_in_p_and_never_by_itself);
  RUN_TEST(test_row_2_the_throttle_drives_in_driver_and_in_unsure);
  RUN_TEST(test_the_wheel_shares_the_power_between_the_sides);
  RUN_TEST(test_nobody_goes_over_the_limit);
  RUN_TEST(test_row_3_a_released_throttle_slows_down_gently);
  RUN_TEST(test_row_4_the_brake_always_cuts_at_once);
  RUN_TEST(test_row_5_a_hand_on_the_controls_takes_the_car);
  RUN_TEST(test_the_throttle_goes_on_from_the_speed_of_the_autopilot);
  RUN_TEST(test_a_hand_also_answers_what_nobody_answered);
  RUN_TEST(test_row_6_a_lost_phone_stops_the_car);
  RUN_TEST(test_a_lost_phone_does_not_touch_the_autopilot);
  RUN_TEST(test_row_7_an_obstacle_cuts_forward_and_lets_r_out);
  RUN_TEST(test_a_message_from_before_the_cut_does_not_move_the_car_forward);
  RUN_TEST(test_gears_change_standing_still_with_the_brake);
  RUN_TEST(test_row_8_the_phone_never_grants_auto);
  RUN_TEST(test_a_silenced_car_does_not_move_by_hand);
  RUN_TEST(test_phone_messages);
  RUN_TEST(test_one_phone_drives_and_the_others_watch);
  RUN_TEST(test_what_the_phone_shows);
  RUN_TEST(test_the_password_is_easy_to_type);
}

}  // namespace manual_tests
