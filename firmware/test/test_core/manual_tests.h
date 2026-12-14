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
          const int limit = kLevelMaxPct[level < 1 || g == Gear::R ? 0 : level > kLevels ? kLevels - 1 : level - 1];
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

void test_row_9_the_paddles_count_only_in_d() {
  HandCar c;
  const auto in = [&](Gear g) {  // the phone says speed 3 all the time, also while the lever moves
    c.phone = Controls{};
    c.phone.brake = true, c.phone.level = 3;
    c.run(500);
    TEST_ASSERT_TRUE(c.manual.shift(g, c.now));
    c.phone.brake = false;
    c.run(200);
  };
  const auto full = [&](int level) { c.throttle(100, 0, level), c.run(1500); };
  in(Gear::R);
  for (const int level : {1, 2, 3}) {
    full(level);
    TEST_ASSERT_TRUE(c.is(-kLevelMaxPct[0], -kLevelMaxPct[0]));
  }
  for (const Gear before : {Gear::N, Gear::P, Gear::R}) {
    in(before);
    in(Gear::D);
    full(3);  // what the phone said before it knew of D, and for as long as it does not say 1
    TEST_ASSERT_TRUE(c.is(kLevelMaxPct[0], kLevelMaxPct[0]));
    TEST_ASSERT_EQUAL_UINT8(1, c.manual.level());
    full(1);
    full(3);  // and from 1, the paddles
    TEST_ASSERT_TRUE(c.is(kLevelMaxPct[2], kLevelMaxPct[2]));
  }

  HandCar own;  // also when it is the autopilot who puts it in D
  own.phone.level = 3;
  own.drive_alone();
  own.throttle(100, 0, 3), own.run(1500);
  TEST_ASSERT_TRUE(own.is(kLevelMaxPct[0], kLevelMaxPct[0]));

  HandCar stays;  // but not when the lever never left D: there the phone goes on showing the 3 that it says
  stays.put_in(Gear::D);
  stays.phone.level = 3;
  stays.run(100);
  stays.drive_alone();
  stays.phone_talks = false;
  stays.run(1000);
  stays.phone_talks = true;
  stays.throttle(100, 0, 3), stays.run(1500);
  TEST_ASSERT_TRUE(stays.is(kLevelMaxPct[2], kLevelMaxPct[2]));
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
  brake.brake = brake.touched = true;
  throttle.throttle = 100;
  wheel.steering = 20, wheel.touched = true;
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

// HOLD keeps the brake pressed with no thumb on it, and the wheel stays where it was left: neither is a person.
void test_what_stays_by_itself_takes_nothing() {
  HandCar c;
  c.phone.brake = true;
  c.phone.steering = -40;
  c.run(1000);
  c.drive_alone();
  c.says(Takeover::Auto, TakeoverReason::PathClear);
  c.run(2000);
  TEST_ASSERT_EQUAL_INT(0, c.takes);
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
  c.phone.throttle = 0;
  c.phone.brake = true;
  c.run(51);
  TEST_ASSERT_TRUE(c.still());
  TEST_ASSERT_FALSE(c.manual.shift(Gear::R, c.now));  // the power is cut, and the car still rolls for a moment
  c.run(kStandStillMs);
  TEST_ASSERT_EQUAL(Gear::D, c.manual.gear());  // what was refused is not kept for later
  TEST_ASSERT_TRUE(c.manual.shift(Gear::R, c.now));
  TEST_ASSERT_EQUAL(Gear::R, c.manual.gear());
  c.phone.brake = false;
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

void test_no_gear_changes_with_the_throttle_pressed() {
  // With HOLD the brake stays pressed by itself, and in P a thumb on the throttle does nothing that anybody sees. The first
  // gear would set the car off at once, at all that the thumb asks.
  for (const Gear from : {Gear::P, Gear::R, Gear::N, Gear::D}) {
    for (const Gear to : {Gear::P, Gear::R, Gear::N, Gear::D}) {
      if (from == to) continue;
      for (const int pct : {1, 50, 100}) {
        HandCar c;
        c.put_in(Gear::D), c.put_in(from);
        c.throttle(pct);
        c.phone.brake = true;
        c.run(500);
        TEST_ASSERT_TRUE(c.still() && !c.manual.shift(to, c.now) && c.manual.gear() == from);
        c.phone.throttle = 0;  // the thumb may stay there, if it asks for nothing
        c.phone.touched = true;
        c.run(51);
        TEST_ASSERT_EQUAL(from, c.manual.gear());  // what was refused is not kept for later
        TEST_ASSERT_TRUE(c.manual.shift(to, c.now) && c.manual.gear() == to);
      }
    }
  }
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

void test_row_8_the_lever_goes_to_d_before_the_car_is_given() {
  for (const Gear from : {Gear::P, Gear::R, Gear::N}) {
    HandCar c;
    c.put_in(Gear::D), c.put_in(from);
    if (from == Gear::R) {
      c.throttle(100);
      TEST_ASSERT_FALSE(c.manual.start_giving(c.autopilot, c.now));  // moving
      c.phone = Controls{};
      c.phone.brake = true;
      c.run(51);
      for (uint32_t ms = 51; ms < kStandStillMs; ++ms, c.step())  // and until it stands still for as long as a gear needs
        TEST_ASSERT_TRUE(!c.manual.still() && !c.manual.start_giving(c.autopilot, c.now) && c.manual.gear() == Gear::R);
      c.run(51);
    }
    c.phone.steering = 60;  // HOLD and a turned wheel are not a hand
    c.phone.brake = false;
    c.run(50);
    TEST_ASSERT_TRUE(!c.manual.start_giving(c.autopilot, c.now) && c.manual.gear() == from);  // without the brake, nothing
    c.phone.brake = true;
    c.run(50);
    TEST_ASSERT_TRUE(c.manual.start_giving(c.autopilot, c.now));
    TEST_ASSERT_TRUE(c.manual.giving() && c.manual.gear() == Gear::D);
    for (uint32_t ms = 1; ms < kShowDriveMs; ++ms) {
      c.step();
      TEST_ASSERT_TRUE(c.manual.goes_on_giving(c.autopilot, true, c.now) && !c.manual.shown(c.now) && c.still());
    }
    c.step();
    TEST_ASSERT_TRUE(c.manual.goes_on_giving(c.autopilot, true, c.now) && c.manual.shown(c.now) && c.still());
  }
  HandCar near;
  near.put_in(Gear::R);
  near.phone.brake = true;
  near.laser.mm = near.ultrasonic.mm = 100;
  near.run(21);
  TEST_ASSERT_TRUE(!near.manual.start_giving(near.autopilot, near.now) && near.manual.gear() == Gear::R);
  HandCar gone;
  gone.phone_talks = false;
  gone.run(kRemoteLostMs);
  TEST_ASSERT_FALSE(gone.manual.start_giving(gone.autopilot, gone.now));
}

void test_whatever_happens_in_the_middle_leaves_the_car_with_the_person() {
  enum What { Throttle, Brake, NoBrake, Wheel, LateHand, Obstacle, Gone, Wrong, Silenced, Lever, kAll };
  for (int what = 0; what < kAll; ++what) {
    for (const uint32_t after : {1u, 250u, kShowDriveMs - 60}) {
      HandCar c;
      c.put_in(Gear::R);
      c.phone.brake = true;
      c.run(400);
      TEST_ASSERT_TRUE(c.manual.start_giving(c.autopilot, c.now));
      bool kept = false, fine = true;
      const auto run = [&](uint32_t ms) {
        for (uint32_t i = 0; i < ms && !kept; ++i) {
          c.step();
          kept = !c.manual.goes_on_giving(c.autopilot, fine, c.now);
        }
      };
      run(after);
      TEST_ASSERT_FALSE(kept);
      if (what == Wrong) fine = false;
      if (what == Throttle) c.phone.throttle = 100;
      if (what == Brake) c.phone.brake = c.phone.touched = c.phone.foot = true;  // a finger alone on the brake, after the press
      if (what == NoBrake) c.phone.brake = false;
      if (what == Wheel) c.phone.touched = true;
      if (what == LateHand) { Controls late; late.touched = true; c.manual.late(late); kept = !c.manual.goes_on_giving(c.autopilot, true, c.now); }
      if (what == Obstacle) c.laser.mm = c.ultrasonic.mm = 100;
      if (what == Gone) c.phone_talks = false;
      if (what == Silenced) c.autopilot.silence(true);
      if (what == Lever) { c.phone.brake = true; c.run(50); TEST_ASSERT_TRUE(c.manual.shift(Gear::N, c.now)); }
      if (what == Gone) run(kRemoteLostMs + 1);  // it may be noticed a little later, and the car is only asked for after that
      else run(51);
      TEST_ASSERT_TRUE(kept && !c.manual.giving() && !c.manual.shown(c.now) && c.still());
      c.run(1);
      TEST_ASSERT_EQUAL(what == Gone ? Gear::P : what == Lever ? Gear::N : Gear::D, c.manual.gear());
      TEST_ASSERT_FALSE(c.autopilot.has_the_car());
      if (what != Throttle) continue;
      c.run(3000);  // the thumb that ended it stays there, and it was for R: nothing moves
      TEST_ASSERT_TRUE(c.still());
      c.throttle(0);
      c.throttle(100);
      TEST_ASSERT_TRUE(c.is(kLevelMaxPct[0], kLevelMaxPct[0]));
    }
  }
}

// The finger on the brake at the press is waited for only while it is the only one down. A thumb on the wheel is a hand: at the
// press nothing starts, and later it keeps the car.
void test_row_8_only_the_finger_alone_on_the_brake_is_waited_for() {
  HandCar c;
  c.put_in(Gear::R);
  c.phone.brake = c.phone.touched = true;  // HOLD, and a thumb on the wheel
  c.run(400);
  TEST_ASSERT_TRUE(!c.manual.start_giving(c.autopilot, c.now) && !c.manual.giving() && c.manual.gear() == Gear::R);
  c.phone.foot = true;  // now the only finger is the one on the brake
  c.run(50);
  TEST_ASSERT_TRUE(c.manual.start_giving(c.autopilot, c.now) && c.manual.gear() == Gear::D);
  for (uint32_t ms = 0; ms < 2 * kShowDriveMs; ++ms) {  // as long as it stays
    c.step();
    TEST_ASSERT_TRUE(c.manual.goes_on_giving(c.autopilot, true, c.now) && !c.manual.shown(c.now));
  }
  c.manual.late(c.phone);  // that finger alone, in a message that came late, is no hand
  TEST_ASSERT_TRUE(c.manual.goes_on_giving(c.autopilot, true, c.now));
  c.phone.foot = false;  // a thumb grabs the wheel too
  bool kept = false;
  for (uint32_t ms = 0; ms < 51 && !kept; ++ms) {
    c.step();
    kept = !c.manual.goes_on_giving(c.autopilot, true, c.now);
  }
  TEST_ASSERT_TRUE(kept && !c.manual.giving() && c.still());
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
  TEST_ASSERT_TRUE(parse_phone("c 60 -35 0 1 2 255 4294967295", m));
  TEST_ASSERT_EQUAL(PhoneMessage::Kind::Controls, m.kind);
  TEST_ASSERT_TRUE(m.controls.throttle == 60 && m.controls.steering == -35 && !m.controls.brake && m.controls.touched &&
                   m.controls.level == 2 && m.controls.cuts_seen == 255);
  TEST_ASSERT_TRUE(parse_phone("c 0 0 1 0 3 0 4294967295", m) && m.controls.brake && !m.controls.touched && !m.controls.foot);
  TEST_ASSERT_TRUE(parse_phone("c 0 -35 1 1 1 0 7", m) && m.controls.touched && !m.controls.foot);
  TEST_ASSERT_TRUE(parse_phone("c 0 -35 1 2 1 0 7", m) && m.controls.brake && m.controls.touched && m.controls.foot);  // alone on the brake
  TEST_ASSERT_TRUE(parse_phone("g R 4294967295", m) && m.kind == PhoneMessage::Kind::Shift && m.gear == Gear::R);
  TEST_ASSERT_TRUE(parse_phone("b 4294967295", m) && m.kind == PhoneMessage::Kind::Button);
  TEST_ASSERT_TRUE(parse_phone("x", m) && m.kind == PhoneMessage::Kind::Goodbye);
  for (const char* bad : {"", "c", "c 60 7", "c 60 0 0 1 7", "c 101 0 0 0 1 0 7", "c -1 0 0 0 1 0 7", "c 0 101 0 0 1 0 7",
                          "c 0 -101 0 0 1 0 7", "c 0 0 2 0 1 0 7", "c 0 0 0 2 1 0 7", "c 1 0 1 2 1 0 7", "c 0 0 1 3 1 0 7",
                          "c 0 0 0 0 0 0 7", "c 0 0 0 0 4 0 7",
                          "c 0 0 0 0 1 256 7", "c 0 0 0 0 1 -1 7", "c 0 0 0 0 1 0 9 7", "c 99999999999 0 0 0 1 0 7", "C 0 0 0 0 1 0 7",
                          "c a 0 0 0 1 0 7", "g", "g X 7", "g RR 7", "g  R 7", "bb", "x ", "x 7",
                          // and with no moment of the car, or with one that is none, nothing is an order
                          "c 0 0 0 0 1 0", "g R", "b", "b ", "b -7", "b 7 ", "b 7 7", "b 4294967296", "b 10000000000", "g R "}) {
    m.kind = PhoneMessage::Kind::Button;
    TEST_ASSERT_FALSE_MESSAGE(parse_phone(bad, m), bad);
    TEST_ASSERT_EQUAL(PhoneMessage::Kind::Button, m.kind);  // and nothing was written
  }
}

void test_one_phone_drives_and_the_others_watch() {
  MotorRule autopilot;
  ManualDrive manual;
  Phones phones;
  const auto says = [&](int who, const char* text, uint32_t now) {
    char with[48];
    snprintf(with, sizeof(with), strcmp(text, "x") == 0 ? "%s" : "%s %lu", text, static_cast<unsigned long>(now));
    return phones.message(who, with, now, manual);
  };
  TEST_ASSERT_EQUAL(Phones::kNobody, phones.driver());
  says(1, "c 0 0 1 1 1 0", 1000);
  TEST_ASSERT_EQUAL_INT(1, phones.driver());
  says(2, "c 0 0 0 0 1 0", 1010);  // the second one changes nothing: the brake of the first is still pressed
  says(2, "x", 1015);
  TEST_ASSERT_EQUAL_INT(1, phones.driver());
  manual.update(autopilot, 1020);
  TEST_ASSERT_EQUAL(PhoneAsks::Nothing, says(2, "g D", 1020));  // nor its lever: not even a line in the log
  TEST_ASSERT_EQUAL(Gear::P, manual.gear());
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
    write_view(text, sizeof(text), car_view(c.qnx, fresh, true, c.manual, 4294967295u));
    TEST_ASSERT_EQUAL_STRING(expected, text);
  };
  shows(true, "{\"s\":\"DRIVER\",\"w\":\"driver took over\",\"f\":\"\",\"t\":0,\"r\":0,\"g\":\"P\",\"m\":0,\"b\":1,\"k\":0,\"n\":4294967295,\"a\":\"\"}");
  c.qnx.still_wrong = TakeoverReason::SensorsDisagree;
  shows(true, "{\"s\":\"DRIVER\",\"w\":\"driver took over\",\"f\":\"sensors disagree\",\"t\":0,\"r\":0,\"g\":\"P\",\"m\":0,\"b\":0,\"k\":0,\"n\":4294967295,\"a\":\"\"}");
  shows(false, "{\"s\":\"UNSURE\",\"w\":\"no fresh decision\",\"f\":\"\",\"t\":0,\"r\":0,\"g\":\"P\",\"m\":0,\"b\":0,\"k\":0,\"n\":4294967295,\"a\":\"\"}");
  write_view(text, sizeof(text), car_view(c.qnx, false, false, c.manual, 0));  // QNX never spoke: not a loss
  TEST_ASSERT_EQUAL_STRING("{\"s\":\"DRIVER\",\"w\":\"waiting for QNX\",\"f\":\"\",\"t\":0,\"r\":0,\"g\":\"P\",\"m\":0,\"b\":0,\"k\":0,\"n\":0,\"a\":\"\"}", text);
  c.qnx = TakeoverDecision{};
  c.qnx.decision = Takeover::TakeOver, c.qnx.reason = TakeoverReason::SensorMissing;
  c.qnx.seconds_left = 6, c.qnx.raised = true;
  shows(true, "{\"s\":\"TAKEOVER\",\"w\":\"sensor missing\",\"f\":\"\",\"t\":6,\"r\":1,\"g\":\"P\",\"m\":0,\"b\":0,\"k\":0,\"n\":4294967295,\"a\":\"\"}");

  c.says(Takeover::Driver, TakeoverReason::DriverTook);  // by hand, in front of something: STOP, whatever QNX calls it
  c.put_in(Gear::D);
  c.laser.mm = 100;
  c.run(50);
  shows(true, "{\"s\":\"STOP\",\"w\":\"obstacle ahead\",\"f\":\"\",\"t\":0,\"r\":0,\"g\":\"D\",\"m\":0,\"b\":3,\"k\":1,\"n\":4294967295,\"a\":\"\"}");
  c.put_in(Gear::R);
  c.run(50);
  TEST_ASSERT_EQUAL_STRING("DRIVER", car_view(c.qnx, true, true, c.manual, 0).state);

  TEST_ASSERT_FALSE(car_view(c.qnx, true, true, c.manual, 0).gives_back);  // the button is off with something in the way,
  TEST_ASSERT_TRUE(car_view(c.qnx, true, true, c.manual, 0).near);        // and the page knows why, also with the brake on
  c.laser.mm = 900;
  c.run(50);
  TEST_ASSERT_TRUE(car_view(c.qnx, true, true, c.manual, 0).gives_back);
  c.throttle(50);
  c.phone = Controls{};
  c.phone.brake = true;
  c.run(60);
  TEST_ASSERT_TRUE(c.still() && !car_view(c.qnx, true, true, c.manual, 0).gives_back);  // and until the car stands still
  c.run(kStandStillMs);
  TEST_ASSERT_TRUE(c.manual.start_giving(c.autopilot, c.now));
  c.qnx.seconds_left = 0, c.qnx.raised = false;
  shows(true, "{\"s\":\"DRIVER\",\"w\":\"driver took over\",\"f\":\"\",\"t\":0,\"r\":0,\"g\":\"D\",\"m\":0,\"b\":2,\"k\":1,\"n\":4294967295,\"a\":\"\"}");
}

// Row 10: with a sensor that does not answer the car still drives, but at speed 1, whatever the paddles say. R as always.
void test_row_10_a_silent_sensor_leaves_speed_1() {
  for (int which = 0; which < 3; ++which) {  // the laser, the ultrasonic one, or both
    HandCar c;
    c.put_in(Gear::D);
    if (which != 1) c.laser = Distance{};
    if (which != 0) c.ultrasonic = Distance{};
    c.run(100);
    c.throttle(100, 0, 1);
    c.throttle(100, 0, 3);
    TEST_ASSERT_TRUE(c.is(kLevelMaxPct[0], kLevelMaxPct[0]));
    TEST_ASSERT_EQUAL(which == 2 ? Alone::NoneAnswers : which == 0 ? Alone::LaserMissing : Alone::UltrasonicMissing, c.manual.alone());
    c.put_in(Gear::R);
    c.throttle(100);
    TEST_ASSERT_TRUE(c.is(-kLevelMaxPct[0], -kLevelMaxPct[0]));
  }
  HandCar c;  // the same press with both sensors: the top speed
  c.put_in(Gear::D);
  c.throttle(100, 0, 1);
  c.throttle(100, 0, 3);
  TEST_ASSERT_TRUE(c.is(kLevelMaxPct[2], kLevelMaxPct[2]));
}

// Row 10 and S3, point 3: the one that is left sees something, and nothing lets the car go forward. R gets out.
void test_row_10_the_sensor_left_still_stops_the_car() {
  for (const bool laser_left : {true, false}) {
    HandCar c;
    c.put_in(Gear::D);
    (laser_left ? c.ultrasonic : c.laser) = Distance{};
    (laser_left ? c.laser : c.ultrasonic).mm = 100;
    c.run(100);
    for (int i = 0; i < 3; ++i) {  // released and pressed again: it is not a disagreement
      c.throttle(100);
      c.run(500);
      TEST_ASSERT_TRUE(c.still());
      c.throttle(0);
      c.run(200);
    }
    c.put_in(Gear::R);
    c.throttle(100);
    TEST_ASSERT_TRUE(c.is(-kLevelMaxPct[0], -kLevelMaxPct[0]));
  }
}

// Row 11 (S3): only one of the two sees it. The first time it cuts; released and pressed again, it goes on slowly.
void test_row_11_only_one_sees_it() {
  for (const bool by_laser : {true, false}) {
    HandCar c;
    c.put_in(Gear::D);
    c.throttle(100, 0, 1);
    c.throttle(100, 0, 3);
    (by_laser ? c.laser : c.ultrasonic).mm = 100;  // a damaged laser, or a glass that only the sound sees
    c.run(60);
    TEST_ASSERT_TRUE(c.still() && c.manual.blocked());
    c.run(1000);  // however long it stays pressed
    TEST_ASSERT_TRUE(c.still());
    c.throttle(0);
    c.run(100);
    TEST_ASSERT_TRUE(c.manual.lets_one_sensor());
    c.throttle(100, 0, 3);
    TEST_ASSERT_TRUE(c.is(kLevelMaxPct[0], kLevelMaxPct[0]));  // slowly, whatever the paddles say
    TEST_ASSERT_TRUE(c.manual.state() == MotorState::ByHand && !c.manual.blocked());
    (by_laser ? c.laser : c.ultrasonic).mm = 900;  // it was nothing: the press goes on, and at speed 1 until it is released
    c.run(200);
    TEST_ASSERT_TRUE(c.is(kLevelMaxPct[0], kLevelMaxPct[0]));
  }
  HandCar standing;  // it appears with the throttle already released: the first press is the one that is cut
  standing.put_in(Gear::D);
  standing.ultrasonic.mm = 100;
  standing.run(200);
  TEST_ASSERT_FALSE(standing.manual.lets_one_sensor());
  standing.throttle(100);
  standing.run(200);
  TEST_ASSERT_TRUE(standing.still());
}

// Row 11: both see it, and it is a new cut that nothing lets go. The gear ends it too. And a phone that does not know of the
// cut lets nothing go.
void test_row_11_ends_with_both_with_the_gear_and_for_a_late_phone() {
  HandCar c;
  c.put_in(Gear::D);
  c.ultrasonic.mm = 100;
  c.run(60);
  const auto release_and_press = [&] {
    c.throttle(0);
    c.run(100);
    c.throttle(100);
  };
  c.throttle(100);
  TEST_ASSERT_TRUE(c.still());
  release_and_press();
  TEST_ASSERT_TRUE(c.is(kLevelMaxPct[0], kLevelMaxPct[0]));
  const uint8_t cuts = c.manual.cuts();
  c.laser.mm = 150;  // now both see it
  c.run(60);
  TEST_ASSERT_TRUE(c.still());
  TEST_ASSERT_EQUAL_UINT8(cuts + 1, c.manual.cuts());
  for (int i = 0; i < 2; ++i) {
    release_and_press();
    c.run(300);
    TEST_ASSERT_TRUE(c.still());
  }
  c.laser.mm = 900;  // only one again: it starts over, and the press that is down is the one that is cut
  c.run(200);
  TEST_ASSERT_TRUE(c.still());
  release_and_press();
  TEST_ASSERT_TRUE(c.is(kLevelMaxPct[0], kLevelMaxPct[0]));
  c.put_in(Gear::R);  // the gear ends it: back in D, the first press is cut again
  c.put_in(Gear::D);
  c.throttle(100);
  TEST_ASSERT_TRUE(c.still());
  release_and_press();
  TEST_ASSERT_TRUE(c.is(kLevelMaxPct[0], kLevelMaxPct[0]));

  HandCar wall;  // 290 and 310 mm agree on a wall: no doubt, and nothing lets it go
  wall.put_in(Gear::D);
  wall.laser.mm = 290, wall.ultrasonic.mm = 310;
  wall.run(60);
  wall.throttle(100);
  wall.throttle(0);
  wall.run(100);
  wall.throttle(100);
  wall.run(200);
  TEST_ASSERT_TRUE(wall.still() && wall.manual.alone() == Alone::No && !wall.manual.lets_one_sensor());

  HandCar feet;  // the brake and the throttle at once: that press is not the one that is cut
  feet.put_in(Gear::D);
  feet.ultrasonic.mm = 100;
  feet.run(60);
  feet.phone = Controls{};
  feet.phone.throttle = 100, feet.phone.brake = true, feet.phone.touched = true;
  feet.run(200);
  feet.throttle(0);
  feet.run(100);
  TEST_ASSERT_FALSE(feet.manual.lets_one_sensor());
  feet.throttle(100);
  TEST_ASSERT_TRUE(feet.still());

  HandCar left;  // the one that does not see it goes silent: the one that sees it is alone, and that is a new cut
  left.put_in(Gear::D);
  left.ultrasonic.mm = 100;
  left.run(60);
  left.throttle(100);
  left.throttle(0);
  left.run(100);
  left.throttle(100);
  TEST_ASSERT_TRUE(left.is(kLevelMaxPct[0], kLevelMaxPct[0]));
  const uint8_t before = left.manual.cuts();
  left.laser = Distance{};
  left.run(60);
  TEST_ASSERT_TRUE(left.still());
  TEST_ASSERT_EQUAL_UINT8(before + 1, left.manual.cuts());

  HandCar late;
  late.put_in(Gear::D);
  late.phone_is_late = true;
  late.ultrasonic.mm = 100;
  late.run(60);
  late.throttle(100);
  late.throttle(0);
  late.run(100);
  late.throttle(100);
  late.run(200);
  TEST_ASSERT_TRUE(late.still() && !late.manual.lets_one_sensor());
}

// Row 12: a press with one sensor alone moves the car for kOneSensorPressMs at most. Released, the next one moves it again:
// the car is never stuck, and it never goes on blind unless the person asks again.
void test_row_12_one_press_with_one_sensor_is_short() {
  for (const bool fault : {true, false}) {
    HandCar c;
    c.put_in(Gear::D);
    if (fault) {
      c.laser = Distance{};
      c.run(100);
    } else {
      c.ultrasonic.mm = 100;
      c.run(60);
      c.throttle(100);
      c.throttle(0);
      c.run(100);
    }
    c.throttle(100);
    c.run(kOneSensorPressMs - 100);
    TEST_ASSERT_TRUE(c.is(kLevelMaxPct[0], kLevelMaxPct[0]));
    c.run(100);
    TEST_ASSERT_TRUE(c.still() && c.manual.capped());
    TEST_ASSERT_EQUAL(MotorState::OneSensorCap, c.manual.state());
    c.run(5000);
    TEST_ASSERT_TRUE(c.still());
    c.throttle(0);
    c.run(100);
    TEST_ASSERT_FALSE(c.manual.capped());
    c.throttle(100);
    TEST_ASSERT_TRUE(c.is(kLevelMaxPct[0], kLevelMaxPct[0]));
    (fault ? c.laser : c.ultrasonic) = Distance{900, true};
    c.run(40);
    AloneCase k;
    TEST_ASSERT_TRUE(c.manual.closed_case(k));
    TEST_ASSERT_TRUE(k.capped && k.presses == 2);  // the one that was cut first is not one that moved it
  }
}

// Row 12: the sensor answers again with the throttle down, and nothing speeds up by itself until it is released.
void test_row_12_speed_1_until_the_throttle_is_released() {
  HandCar c;
  c.put_in(Gear::D);
  c.laser = Distance{};
  c.run(100);
  c.throttle(100, 0, 1);
  c.throttle(100, 0, 3);
  TEST_ASSERT_TRUE(c.is(kLevelMaxPct[0], kLevelMaxPct[0]));
  c.laser = Distance{900, true};
  c.run(500);
  TEST_ASSERT_TRUE(c.is(kLevelMaxPct[0], kLevelMaxPct[0]));
  c.throttle(0);
  c.run(100);
  c.throttle(100, 0, 3);
  TEST_ASSERT_TRUE(c.is(kLevelMaxPct[2], kLevelMaxPct[2]));
}

// Every case leaves a record: what each sensor saw, the presses and how long it had power forward.
void test_every_case_is_written_down() {
  HandCar c;
  c.put_in(Gear::D);
  AloneCase k;
  TEST_ASSERT_FALSE(c.manual.closed_case(k));
  c.laser = Distance{};
  c.run(100);
  for (int i = 0; i < 2; ++i) {
    c.throttle(100);
    c.run(440);  // half a second pressed, and then it slows down by itself
    c.throttle(0);
    c.run(2000);
  }
  c.laser = Distance{900, true};
  c.run(40);
  TEST_ASSERT_TRUE(c.manual.closed_case(k));
  TEST_ASSERT_FALSE(c.manual.closed_case(k));  // once
  TEST_ASSERT_EQUAL(Alone::LaserMissing, k.kind);
  TEST_ASSERT_FALSE(k.laser_first.valid || k.laser_last.valid);
  TEST_ASSERT_TRUE(k.ultrasonic_first.valid && k.ultrasonic_first.mm == 900 && k.ultrasonic_last.mm == 900);
  TEST_ASSERT_EQUAL_UINT16(2, k.presses);
  TEST_ASSERT_FALSE(k.capped);
  // Each press: 500 ms at speed 1 and some 750 ms of the gentle stop.
  TEST_ASSERT_UINT32_WITHIN(150, 2500, k.forward_ms);
  TEST_ASSERT_UINT32_WITHIN(40, 5220, k.ended_ms - k.began_ms);  // 100 + 2 x (60 + 440 + 60 + 2000)

  c.ultrasonic.mm = 120;  // a disagreement with no press
  c.run(300);
  c.ultrasonic.mm = 900;
  c.run(40);
  TEST_ASSERT_TRUE(c.manual.closed_case(k));
  TEST_ASSERT_EQUAL(Alone::OnlyOneSees, k.kind);
  TEST_ASSERT_TRUE(k.ultrasonic_first.mm == 120 && k.laser_first.mm == 900 && k.presses == 0 && k.forward_ms == 0);

  c.laser.mm = 100;  // a hand that reaches one sensor first is no case
  c.run(40);
  c.laser.mm = 900;
  c.run(200);
  TEST_ASSERT_FALSE(c.manual.closed_case(k));
}

// Never AUTO with one sensor: a press with one silent gives nothing, and neither does one that goes silent before the first AUTO.
void test_the_autopilot_never_starts_with_one_sensor() {
  for (const bool before : {true, false}) {
    HandCar c;
    if (before) c.ultrasonic = Distance{}, c.run(40);
    c.autopilot.driver(DriverRequest::GiveBack);
    if (!before) c.ultrasonic = Distance{}, c.run(40);
    c.says(Takeover::Auto, TakeoverReason::PathClear);  // a QNX that would say AUTO all the same
    c.run(2000);
    TEST_ASSERT_TRUE(c.still() && !c.autopilot.has_the_car());
    c.ultrasonic = Distance{900, true};  // back, and that moves nothing either: a person does
    c.run(1000);
    TEST_ASSERT_TRUE(c.still());
  }
  HandCar c;  // once the autopilot drives, a sensor that fails is a warning: it goes on, as before
  c.drive_alone();
  c.ultrasonic = Distance{};
  c.says(Takeover::TakeOver, TakeoverReason::SensorMissing);
  c.run(1000);
  TEST_ASSERT_EQUAL(MotorState::Running, c.manual.state());

  HandCar stopped;  // after a STOP it does not set off again with one sensor, whatever QNX says
  stopped.drive_alone();
  stopped.says(Takeover::Stop, TakeoverReason::Obstacle);
  stopped.run(400);
  TEST_ASSERT_TRUE(stopped.still());
  stopped.ultrasonic = Distance{};
  stopped.says(Takeover::TakeOver, TakeoverReason::SensorMissing);
  stopped.run(2000);
  TEST_ASSERT_TRUE(stopped.still());

  HandCar giving;  // a sensor that goes silent while the car is being given ends it
  giving.put_in(Gear::D);
  giving.phone = Controls{};
  giving.phone.brake = true;
  giving.run(500);
  TEST_ASSERT_TRUE(giving.manual.start_giving(giving.autopilot, giving.now));
  TEST_ASSERT_TRUE(giving.manual.goes_on_giving(giving.autopilot, true, giving.now));
  giving.ultrasonic = Distance{};
  giving.run(40);
  TEST_ASSERT_FALSE(giving.manual.goes_on_giving(giving.autopilot, true, giving.now));

  HandCar phone;  // and the button of the phone does not even start giving it
  phone.put_in(Gear::D);
  phone.ultrasonic = Distance{};
  phone.phone = Controls{};
  phone.phone.brake = true;
  phone.run(500);
  TEST_ASSERT_FALSE(phone.manual.start_giving(phone.autopilot, phone.now));
}

// What the phone says meanwhile, fixed for as long as each case lasts.
void test_the_phone_says_why_it_goes_slowly() {
  HandCar c;
  const auto says = [&](const char* expected) {
    TEST_ASSERT_EQUAL_STRING(expected, car_view(c.qnx, true, true, c.manual, c.now).alone);
  };
  c.put_in(Gear::D);
  says("");
  c.laser = Distance{};
  c.run(40);
  says("Laser does not answer \xC2\xB7 speed 1");
  c.put_in(Gear::P);  // in any gear
  says("Laser does not answer \xC2\xB7 speed 1");
  c.ultrasonic = Distance{};
  c.run(40);
  says("No sensor answers \xC2\xB7 speed 1");
  c.laser = c.ultrasonic = Distance{900, true};
  c.put_in(Gear::D);
  c.ultrasonic.mm = 100;
  c.run(40);
  c.throttle(100);
  says("");  // the first time it is STOP
  TEST_ASSERT_EQUAL_STRING("STOP", car_view(c.qnx, true, true, c.manual, c.now).state);
  c.throttle(0);
  c.run(100);
  says("Only one sensor sees it \xC2\xB7 go slowly");
  c.throttle(100);
  c.run(kOneSensorPressMs);
  says("One sensor only \xC2\xB7 release, then press again");
}

// Everything a phone says after the car spoke at one moment, and when it arrives.
struct Air {
  HandCar c;
  Phones phones;
  Air() { c.phone_talks = false; }
  PhoneAsks arrives(const char* text, uint32_t heard_ms, int who = 1) {
    char with[48];
    snprintf(with, sizeof(with), "%s %lu", text, static_cast<unsigned long>(heard_ms));
    return phones.message(who, with, c.now, c.manual);
  }
  // A healthy phone, which hears the car ten times per second and speaks twice as often.
  void talks(const char* text, uint32_t ms) {
    for (uint32_t i = 0; i < ms; ++i) {
      if (c.now % 50 == 0) arrives(text, c.now / 100 * 100);
      c.step();
    }
  }
  void in_d() {
    talks("c 0 0 1 1 3 0", 500);
    TEST_ASSERT_EQUAL(PhoneAsks::Nothing, arrives("g D", c.now));
    TEST_ASSERT_EQUAL(Gear::D, c.manual.gear());
  }
};

void test_an_order_from_before_a_gap_does_nothing() {
  for (const uint32_t gap : {kRemoteLostMs, kRemoteLostMs + 1, 1000u, 2900u, 5500u, 60000u}) {
    Air a;
    a.in_d();
    a.talks("c 60 0 0 1 3 0", 300);
    TEST_ASSERT_TRUE(a.c.wheels.any());
    const uint32_t heard = a.c.now;
    a.arrives("c 60 0 0 1 3 0", heard);
    a.c.run(gap);
    TEST_ASSERT_TRUE(a.c.still() && a.c.manual.gear() == Gear::P);
    // What was sent meanwhile comes now, all of it: brake, D, throttle, the button.
    a.arrives("c 0 0 1 1 3 0", heard);
    TEST_ASSERT_EQUAL(PhoneAsks::Refused, a.arrives("g D", heard));
    TEST_ASSERT_EQUAL(PhoneAsks::Nothing, a.arrives("b", heard));
    for (int i = 0; i < 20; ++i) {
      a.arrives("c 100 0 0 1 3 0", heard);
      a.c.step();
      TEST_ASSERT_TRUE(a.c.still() && a.c.manual.gear() == Gear::P);
    }
    TEST_ASSERT_EQUAL(PhoneAsks::Nothing, a.arrives("b", a.c.now + 1));  // nor does a moment that has not come yet
    a.talks("c 0 0 1 1 1 0", 500);  // the phone is back: everything works again
    TEST_ASSERT_EQUAL(PhoneAsks::Nothing, a.arrives("g D", a.c.now));
    TEST_ASSERT_EQUAL(PhoneAsks::Press, a.arrives("b", a.c.now));
    a.talks("c 0 0 1 1 1 0", 100);
    a.talks("c 100 0 0 1 3 0", 100);
    TEST_ASSERT_TRUE(a.c.is(80, 80));
  }
}

// Sent right before the phone was lost, and arrived right after: young, and still from before the gap.
void test_a_gap_ends_what_came_before_it() {
  Air a;
  a.in_d();
  a.arrives("c 0 0 0 0 3 0", a.c.now);
  const uint32_t last = a.c.now;
  a.c.run(kRemoteLostMs - 1);
  const uint32_t heard = a.c.now;  // the car still speaks and the phone still hears it
  a.c.run(2);
  TEST_ASSERT_EQUAL(Gear::P, a.c.manual.gear());
  TEST_ASSERT_LESS_THAN_UINT32(kRemoteLostMs, a.c.now - heard);
  TEST_ASSERT_EQUAL(PhoneAsks::Nothing, a.arrives("b", heard));
  TEST_ASSERT_EQUAL(PhoneAsks::Press, a.arrives("b", last + kRemoteLostMs + 1));
}

// An old order moves nothing, but what it stops or takes is stopped and taken, late as it is.
void test_a_late_brake_and_a_late_hand_still_count() {
  for (const char* text : {"c 0 0 1 1 1 0", "c 0 0 0 1 1 0", "c 100 0 0 1 1 0", "c 0 30 0 1 1 0", "b"}) {
    Air a;
    a.talks("c 0 0 0 0 1 0", 200);
    const uint32_t heard = a.c.now;
    a.c.drive_alone();
    a.c.run(900);
    TEST_ASSERT_EQUAL(PhoneAsks::Nothing, a.arrives(text, heard));
    a.arrives("c 0 0 0 0 1 0", heard);  // the hand left, in the same burst
    a.c.step();
    TEST_ASSERT_EQUAL_INT(1, a.c.takes);
    if (strcmp(text, "c 0 0 1 1 1 0") == 0) TEST_ASSERT_TRUE(a.c.still());  // the brake, at once
    a.c.run(2000);
    TEST_ASSERT_TRUE(a.c.still());
    TEST_ASSERT_EQUAL(Takeover::Driver, a.c.qnx.decision);
  }
  Air a;  // a quick tap of the brake, between two turns of the loop
  a.in_d();
  a.talks("c 100 0 0 1 3 0", 200);
  TEST_ASSERT_TRUE(a.c.wheels.any());
  a.arrives("c 0 0 1 1 3 0", a.c.now);
  a.arrives("c 0 0 0 0 3 0", a.c.now);
  a.c.step();
  TEST_ASSERT_TRUE(a.c.still());
}

// loop() was held up and the timer of motors.cpp stopped the wheels: they do not turn again by themselves.
void test_nothing_starts_from_the_power_before_a_held_loop() {
  for (const uint32_t held : {kLoopLostMs + 1, 260u, 300u, 399u}) {
    HandCar c;
    c.put_in(Gear::D);
    c.throttle(100, 0, 3);
    TEST_ASSERT_TRUE(c.is(80, 80));
    c.now += held;
    c.phone.throttle = 0;
    c.manual.controls(c.phone, c.now);  // the thumb left meanwhile
    for (int ms = 0; ms < 2000; ++ms) {
      c.step();
      TEST_ASSERT_TRUE(c.still());
    }
  }
}

void test_only_the_page_of_the_car_opens_the_socket() {
  constexpr char kCar[] = "192.168.4.1";
  TEST_ASSERT_TRUE(is_own_page("http://192.168.4.1", kCar));
  for (const char* other : {"", "null", "http://", "192.168.4.1", "https://192.168.4.1", "http://192.168.4.11", "http://192.168.4.1.example.com",
                            "http://192.168.4.1:81", "http://192.168.4", "http://example.com", "http://192.168.4.1@example.com", "HTTP://192.168.4.1/"})
    TEST_ASSERT_FALSE_MESSAGE(is_own_page(other, kCar), other);
}

void test_whoever_says_too_much_is_sent_away() {
  Talk page;  // 20 per second, and once everything of two seconds together
  uint32_t now = 70000;
  for (int i = 0; i < 2000; ++i) TEST_ASSERT_TRUE(page.takes_one(now += 50));
  for (int i = 0; i < 60; ++i) TEST_ASSERT_TRUE(page.takes_one(now));
  Talk flood;
  uint32_t taken = 0;
  for (int i = 0; i < 10000; ++i) taken += flood.takes_one(70000 + i % 1000);
  TEST_ASSERT_EQUAL_UINT32(kTalkMax, taken);
}

void test_the_longest_view_fits() {
  ManualDrive drive;
  char text[kViewSize + 40];
  for (int why = 0; why <= 9; ++why) {
    for (int alone = 0; alone <= static_cast<int>(Alone::OnlyOneSees); ++alone) {
      for (int how = 0; how < 4; ++how) {
        CarView v = {"TAKEOVER", takeover_reason_name(static_cast<TakeoverReason>(why)), "sensors disagree", 127, true, Gear::D, true, true,
                     true, true, 255, 4294967295u, alone_text(static_cast<Alone>(alone), how & 1, how & 2)};
        write_view(text, sizeof(text), v);
        TEST_ASSERT_LESS_THAN(kViewSize, strlen(text));
      }
    }
  }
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
  RUN_TEST(test_what_stays_by_itself_takes_nothing);
  RUN_TEST(test_the_throttle_goes_on_from_the_speed_of_the_autopilot);
  RUN_TEST(test_a_hand_also_answers_what_nobody_answered);
  RUN_TEST(test_row_6_a_lost_phone_stops_the_car);
  RUN_TEST(test_a_lost_phone_does_not_touch_the_autopilot);
  RUN_TEST(test_row_7_an_obstacle_cuts_forward_and_lets_r_out);
  RUN_TEST(test_a_message_from_before_the_cut_does_not_move_the_car_forward);
  RUN_TEST(test_gears_change_standing_still_with_the_brake);
  RUN_TEST(test_no_gear_changes_with_the_throttle_pressed);
  RUN_TEST(test_row_8_the_phone_never_grants_auto);
  RUN_TEST(test_row_8_the_lever_goes_to_d_before_the_car_is_given);
  RUN_TEST(test_whatever_happens_in_the_middle_leaves_the_car_with_the_person);
  RUN_TEST(test_row_8_only_the_finger_alone_on_the_brake_is_waited_for);
  RUN_TEST(test_row_9_the_paddles_count_only_in_d);
  RUN_TEST(test_a_silenced_car_does_not_move_by_hand);
  RUN_TEST(test_phone_messages);
  RUN_TEST(test_one_phone_drives_and_the_others_watch);
  RUN_TEST(test_what_the_phone_shows);
  RUN_TEST(test_row_10_a_silent_sensor_leaves_speed_1);
  RUN_TEST(test_row_10_the_sensor_left_still_stops_the_car);
  RUN_TEST(test_row_11_only_one_sees_it);
  RUN_TEST(test_row_11_ends_with_both_with_the_gear_and_for_a_late_phone);
  RUN_TEST(test_row_12_one_press_with_one_sensor_is_short);
  RUN_TEST(test_row_12_speed_1_until_the_throttle_is_released);
  RUN_TEST(test_every_case_is_written_down);
  RUN_TEST(test_the_autopilot_never_starts_with_one_sensor);
  RUN_TEST(test_the_phone_says_why_it_goes_slowly);
  RUN_TEST(test_an_order_from_before_a_gap_does_nothing);
  RUN_TEST(test_a_gap_ends_what_came_before_it);
  RUN_TEST(test_a_late_brake_and_a_late_hand_still_count);
  RUN_TEST(test_nothing_starts_from_the_power_before_a_held_loop);
  RUN_TEST(test_only_the_page_of_the_car_opens_the_socket);
  RUN_TEST(test_whoever_says_too_much_is_sent_away);
  RUN_TEST(test_the_longest_view_fits);
  RUN_TEST(test_the_password_is_easy_to_type);
}

}  // namespace manual_tests
