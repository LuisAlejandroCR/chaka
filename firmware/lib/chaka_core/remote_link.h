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

// Phone to car, 20 times per second the first one. k and n are the last ones it heard from the car:
//   c <throttle 0-100> <steering -100 to 100> <brake 0|1> <touched 0|1|2> <level 1-3> <k> <n>
//                   touched 2: the only finger down is on the brake (so brake 1 and throttle 0): Controls::foot
//   g P|R|N|D <n>   the lever was moved there
//   b <n>           the button was pressed
//   x               goodbye: the page is hidden, the phone is locked or turned
// So the car knows how old an order is without the clock of the phone: not more than the time since it said that n.
constexpr size_t kPhoneTextMax = 31;

struct PhoneMessage {
  enum class Kind : uint8_t { Controls, Shift, Button, Goodbye } kind = Kind::Goodbye;
  Controls controls;
  Gear gear = Gear::P;
  uint32_t heard_ms = 0;  // n
};
bool parse_phone(const char* text, PhoneMessage& out);  // false, and out untouched, if it is anything else

enum class PhoneAsks : uint8_t { Nothing = 0, Press = 1, Refused = 2 };  // Refused: the gear did not change

// The first phone that talks drives, and the others only watch. It keeps its place for kSeatMs without an order that counts
// (the car stops long before, at kRemoteLostMs); after that, or if it says goodbye, the next one that talks gets it, in P.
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
  bool giving;              // it was pressed, and the lever is in D for everybody to see it: ManualDrive::giving()
  bool near;                // something in the way, which the button waits for; also with the brake on, when the state is not STOP
  uint8_t cuts;             // ManualDrive::cuts()
  uint32_t said_ms;         // the clock of the car
  const char* alone;        // rows 10 to 12 of manual_drive.h, for as long as they last; or empty
};
// Driving by hand towards something in the way is STOP here: QNX calls it DRIVER, because it is not the one who drives.
CarView car_view(const TakeoverDecision& d, bool fresh, bool ever_heard, const ManualDrive& drive, uint32_t now_ms);

// What the phone says while one sensor at most watches the road (rows 10 to 12 of manual_drive.h). Empty: nothing to say.
// From ManualDrive::alone(), lets_one_sensor() and capped().
const char* alone_text(Alone a, bool lets_go, bool capped);

// Car to phone: {"s":state,"w":why,"f":still wrong,"t":seconds,"r":raised,"g":gear,"m":moving,"b":gives back, or 2 while giving, or 3 near,
// "k":cuts,"n":the clock of the car,"a":alone}
constexpr size_t kViewSize = 224;
void write_view(char* out, size_t size, const CarView& v);

// What a browser says of the page that opens the socket: only the one that the car itself serves may.
bool is_own_page(const char* origin, const char* address_of_the_car);

// How much one phone may say. The page sends 20 messages per second, and after a stall at most those of the two seconds
// that it waits before it gives up; whoever says more than this is not the page, and is sent away.
constexpr uint32_t kTalkMax = 100, kTalkWindowMs = 1000;

class Talk {
 public:
  bool takes_one(uint32_t now_ms);

 private:
  uint32_t since_ = 0, said_ = 0;
};

// The password of the car's Wi-Fi: ten letters and digits that nobody mistakes for another one when typing them.
constexpr size_t kPasswordSize = 11;
void make_password(char (&out)[kPasswordSize], uint32_t (*random)());

}  // namespace chaka
