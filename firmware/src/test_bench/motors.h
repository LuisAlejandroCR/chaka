// motors.h: the pins of the L298N that moves the car: one channel for the two left wheels, one for the two right.
// It only obeys: when the wheels may turn is decided in lib/chaka_core (motor_rule.h and manual_drive.h), which is tested
// on the host.
#pragma once

#include "manual_drive.h"

namespace motors {

// First thing in setup(): every output low. Until this line runs the pins float, so ENA and ENB also need a
// resistor to GND on the car.
void begin();

// What each side turns at. A side at 0 is stopped: braked if the wheels are held, or loose, so the car can be pushed.
// Call it in every loop: if the calls stop for 200 ms because loop() hangs, a timer of its own stops the wheels.
void drive(const chaka::Turning& t);

}  // namespace motors
