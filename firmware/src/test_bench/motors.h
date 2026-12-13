// motors.h: the pins of the L298N that moves the car: one channel for the two left wheels, one for the two right.
// It only obeys: when the wheels may turn is decided in lib/chaka_core/motor_rule.cpp, which is tested on the host.
#pragma once

#include <stdint.h>

namespace motors {

// First thing in setup(): every output low. Until this line runs the pins float, so ENA and ENB also need a
// resistor to GND on the car.
void begin();

// Forward, in % of the PWM; 0 stops that side. Call it in every loop: if the calls stop for 200 ms because loop()
// hangs, a timer of its own stops the wheels.
void drive(uint8_t left_pct, uint8_t right_pct);

}  // namespace motors
