// takeover_frames.h: the CAN frames of the takeover demo (simulated car, QNX takeover guard, box screen).
// OUR OWN demo protocol, like demo_frames.h (the battery demo); it follows no vendor or standard. Pure C++,
// tested on the host. The C side the guard uses is qnx/takeover_guard/takeover_frames.h: change both together.
#pragma once

#include <stdint.h>

#include "chaka_wire.h"

namespace chaka {

constexpr uint32_t kIdCarStatus = 0x120;         // car -> all, every 100 ms and at once when the driver acts
constexpr uint32_t kIdPilotStatus = 0x121;       // simulated autopilot -> all, every 100 ms
constexpr uint32_t kIdTakeoverDecision = 0x230;  // QNX (through the gateway) -> all, every 200 ms

// Flag bits of CarStatus. A sensor that sees nothing in range is valid and far; one that does not answer is not.
constexpr uint8_t kLaserValid = 0x01;
constexpr uint8_t kUltrasonicValid = 0x02;
constexpr uint8_t kFromSensors = 0x04;  // real sensors; clear means the test knobs or typed distances
// The car cut its wheels for an obstacle and no decision has shown yet that QNX heard of it. It repeats in every frame
// until then, so an obstacle that came and went between two frames, or in a lost one, is not missed (see MotorRule).
constexpr uint8_t kObstacleCut = 0x08;
// The car asks for the driver by itself, because it lost the decisions: it is not the answer of a person to a warning.
// A guard that does not know this bit takes it for a press, and a car that does not send it is always a person.
constexpr uint8_t kAsksByItself = 0x10;
// A person drives and the car holds the wheels for an obstacle: only R gets out. It is for who shows the state, so that the
// box and the phone say the same STOP; nobody decides with it. A version that does not know it goes on showing DRIVER.
constexpr uint8_t kBlockedByHand = 0x20;

// What the driver last asked for. It repeats in several frames, so a lost one loses nothing (DriverRequests in
// car_inputs.h); None after a reset changes nothing, so a car that restarts never hands the control back by accident.
enum class DriverRequest : uint8_t { None = 0, Take = 1, GiveBack = 2 };

struct CarStatus {
  uint16_t laser_mm = 0;
  uint16_t ultrasonic_mm = 0;
  uint8_t flags = 0;
  DriverRequest driver = DriverRequest::None;
  uint8_t counter = 0;  // +1 per frame: a frozen sender repeats it and stops counting as alive
};

struct PilotStatus {
  uint8_t confidence_pct = 0;  // 0..100, how sure the simulated autopilot is of its own plan
  uint8_t counter = 0;
};

// Driver is 0 on purpose: a zeroed frame hands the car to the human. TakeOver: something failed, the autopilot goes on
// driving for a few seconds and asks the person to take the car.
enum class Takeover : uint8_t { Driver = 0, Auto = 1, Stop = 2, TakeOver = 3 };

enum class TakeoverReason : uint8_t {
  None = 0,
  DriverTook = 1,
  CarSilent = 2,
  SensorMissing = 3,
  SensorsDisagree = 4,
  PilotSilent = 5,
  LowConfidence = 6,
  Obstacle = 7,
  PathClear = 8,
  NobodyTook = 9,  // the warning ran out with no answer
};

// Five bytes: decision, reason, counter, one more, and the counter of the last CarStatus that QNX had heard when it
// decided: with it the car knows which decisions are older than what it has just seen. With any other length, so from a
// guard or a board of another version, it is refused. The byte before that counter is 0 or:
//   TakeOver            always: the seconds left in the low 7 bits, 1 or more, and kRaised once the warning gets stronger.
//   Driver              only with DriverTook or NobodyTook while something is still wrong: that fault. Without it, a press
//                       of the button gives the car back; after NobodyTook, the second one.
// A firmware from before TakeOver refuses every frame it does not know, hears no fresh decision and stops.
constexpr uint8_t kRaised = 0x80;

struct TakeoverDecision {
  Takeover decision = Takeover::Driver;
  TakeoverReason reason = TakeoverReason::None;
  uint8_t counter = 0;
  uint8_t heard = 0;                                    // the counter of that CarStatus
  uint8_t seconds_left = 0;                             // only TakeOver
  bool raised = false;                                  // only TakeOver
  TakeoverReason still_wrong = TakeoverReason::None;    // only Driver
};

// Whether QNX would give the car back for a press made now: the driver has it, nothing is wrong any more, and no warning
// waits for its answer (after NobodyTook the first press only answers).
bool button_gives_back(const TakeoverDecision& d);

CanFrame pack(const CarStatus& s);
CanFrame pack(const PilotStatus& s);
CanFrame pack(const TakeoverDecision& s);

// Each unpack checks the id, the dlc and the ranges; it returns false and leaves out untouched otherwise.
bool unpack(const CanFrame& f, CarStatus& out);
bool unpack(const CanFrame& f, PilotStatus& out);
bool unpack(const CanFrame& f, TakeoverDecision& out);

// Whether the box may show a decision that could not go out on the bus. AUTO and TAKEOVER only count if the car can
// hear them; DRIVER and STOP are true either way, because a car that hears nothing stops.
bool shows_undelivered(const TakeoverDecision& d);

const char* takeover_name(Takeover d);
const char* takeover_reason_name(TakeoverReason r);

}  // namespace chaka
