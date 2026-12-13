// remote_link.h: what the phone and the car say to each other, as short texts, and which phone drives. Pure logic (no
// Arduino), tested on the host. The network that carries them is src/test_bench/remote.cpp; the page,
// remote_page.js, with the control of web/site/js/remote.js.
// What the messages do is in manual_drive.h.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "manual_drive.h"
#include "takeover_frames.h"

namespace chaka {

// Phone to car, 20 times per second the first one:
//   c <throttle 0-100> <steering -100 to 100> <brake 0|1> <touched 0|1> <level 1-3> <the last "k" it heard>
//   g P|R|N|D   the lever was moved there
//   b           the button was pressed
//   x           goodbye: the page is hidden, the phone is locked or turned
constexpr size_t kPhoneTextMax = 31;

struct PhoneMessage {
  enum class Kind : uint8_t { Controls, Shift, Button, Goodbye } kind = Kind::Goodbye;
  Controls controls;
  Gear gear = Gear::P;
};
bool parse_phone(const char* text, PhoneMessage& out);  // false, and out untouched, if it is anything else

enum class PhoneAsks : uint8_t { Nothing = 0, Press = 1, Refused = 2 };  // Refused: the gear did not change

// The first phone that talks drives, and the others only watch. It keeps its place for kSeatMs without a message (the car
// stops long before, at kRemoteLostMs); after that, or if it says goodbye, the next one that talks gets it, in gear P.
constexpr uint32_t kSeatMs = 3000;

class Phones {
 public:
  static constexpr int kNobody = -1;
  PhoneAsks message(int who, const char* text, uint32_t now_ms, ManualDrive& drive);
  void closed(int who, ManualDrive& drive);
  int driver() const { return driver_; }

 private:
  int driver_ = kNobody;
  uint32_t heard_ms_ = 0;
};

// What the phone shows.
struct CarView {
  const char* state;        // AUTO, STOP, TAKEOVER, DRIVER or UNSURE
  const char* why;
  const char* still_wrong;  // a fault that is still there after a warning, or empty
  uint8_t seconds_left;     // of the warning
  bool raised;
  Gear gear;
  bool moving;
  bool gives_back;          // a press of the button would give the car to the autopilot
  uint8_t cuts;             // ManualDrive::cuts()
};
// Driving by hand towards something in the way is STOP here: QNX calls it DRIVER, because it is not the one who drives.
CarView car_view(const TakeoverDecision& d, bool fresh, bool ever_heard, const ManualDrive& drive);

// Car to phone: {"s":state,"w":why,"f":still wrong,"t":seconds,"r":raised,"g":gear,"m":moving,"b":gives back,"k":cuts}
constexpr size_t kViewSize = 160;
void write_view(char* out, size_t size, const CarView& v);

// The password of the car's Wi-Fi: ten letters and digits that nobody mistakes for another one when typing them.
constexpr size_t kPasswordSize = 11;
void make_password(char (&out)[kPasswordSize], uint32_t (*random)());

}  // namespace chaka
