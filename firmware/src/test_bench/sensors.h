// sensors.h: the two real distance sensors of the test bench, a VL53L0X laser and a US-100 ultrasonic.
// They are read in a task of their own, so a slow or unplugged sensor never delays the frames of the car.
#pragma once

#include "car_inputs.h"

namespace sensors {

bool begin();  // starts the reading task; false if it could not

// The latest readings. One that is older than 300 ms comes out as missing: a stuck sensor must not look alive.
chaka::Distance laser(uint32_t now_ms);
chaka::Distance ultrasonic(uint32_t now_ms);

}  // namespace sensors
