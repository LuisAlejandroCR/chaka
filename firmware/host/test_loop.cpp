// test_loop.cpp: tests of what only src/test_bench/main.cpp does: the order of things inside one loop() of the car.
// It includes the real file and gives it a clock, a bus and wheels of its own; each turn() is one millisecond. The rules
// that main.cpp puts together have their own tests in test/test_core. Run: make test
#include "../src/test_bench/main.cpp"

#include <deque>
#include <string>
#include <vector>

static uint32_t clock_ms = 1000;
static std::string typed;                    // on the serial port
static std::deque<chaka::CanFrame> arriving;  // at the car
struct Sent {
  uint32_t at;
  chaka::CarStatus car;
};
static std::vector<Sent> sent;
static bool turning = false;
static std::deque<remote::Message> air;      // from the phone
static std::string view;                     // what the phone hears
static uint32_t held_ms = 0;                 // what reading one letter of the serial port takes

uint32_t millis() { return clock_ms; }
uint32_t micros() { return clock_ms * 1000; }
void delay(uint32_t) {}
HostSerial Serial;
HostEsp ESP;
int HostSerial::available() { return static_cast<int>(typed.size()); }
int HostSerial::read() {
  const char c = typed[0];
  typed.erase(0, 1);
  clock_ms += held_ms;
  return c;
}
int Preferences::get(const char*, int missing) { return missing; }
void Preferences::put(const char*, int) {}

namespace canbus {
bool begin(Mode, int, int, unsigned long) { return true; }
bool send(const chaka::CanFrame& f, uint32_t) {
  chaka::CarStatus car;
  if (chaka::unpack(f, car)) sent.push_back({clock_ms, car});
  return true;
}
bool receive(chaka::CanFrame& out, uint32_t) {
  if (arriving.empty()) return false;
  out = arriving.front();
  arriving.pop_front();
  return true;
}
Health health() { return {}; }
void service() {}
}  // namespace canbus
namespace sensors {
bool begin() { return true; }
chaka::Distance laser(uint32_t) { return {}; }
chaka::Distance ultrasonic(uint32_t) { return {}; }
}  // namespace sensors
namespace motors {
void begin() {}
void drive(const chaka::Turning& t) { turning = t.any(); }
}  // namespace motors
namespace remote {
bool begin() { return true; }
void print_address() {}
bool receive(Message& out) {
  if (air.empty()) return false;
  out = air.front();
  air.pop_front();
  return true;
}
void publish(const char* text, int) { view = text; }
int phones() { return 0; }
}  // namespace remote

static int checks = 0, failures = 0;
#define CHECK(cond)                                                       \
  do {                                                                    \
    ++checks;                                                             \
    if (!(cond)) {                                                        \
      ++failures;                                                         \
      fprintf(stderr, "FAIL %s:%d %s\n", __func__, __LINE__, #cond);      \
    }                                                                     \
  } while (0)

static void turn(int times = 1) {
  for (int i = 0; i < times; ++i) {
    ++clock_ms;
    loop();
  }
}

// What QNX sends, knowing the CarStatus with this counter.
static void says(chaka::Takeover t, chaka::TakeoverReason why, uint8_t heard) {
  static uint8_t counter = 0;
  chaka::TakeoverDecision d;
  d.decision = t;
  d.reason = why;
  d.counter = ++counter;
  d.heard = heard;
  if (t == chaka::Takeover::TakeOver) d.seconds_left = 5;
  arriving.push_back(chaka::pack(d));
}
static void says(chaka::Takeover t, chaka::TakeoverReason why) { says(t, why, car.counter); }

// Handed over and driving, whatever the test before did.
static void drive() {
  typed = "source sim\n";
  says(chaka::Takeover::Driver, chaka::TakeoverReason::DriverTook);
  turn(chaka::kSlowDownMs + chaka::kStandStillMs + 100);  // a press before it stands still gives nothing
  says(chaka::Takeover::Driver, chaka::TakeoverReason::DriverTook);
  turn(100);
  typed = "driver\n";
  turn(100);
  CHECK(sent.back().car.driver == chaka::DriverRequest::GiveBack);
  says(chaka::Takeover::Auto, chaka::TakeoverReason::PathClear);
  turn(25);
  CHECK(turning);
}

// The warning runs out and the person presses, both in the same loop: the wheels still turn, so it takes the car.
static void a_press_together_with_driver_takes_the_car() {
  for (const bool warned : {true, false}) {
    drive();
    for (int i = 0; i < 6; ++i) {  // past kUndoMs: a second press would be a Take for another reason
      if (warned) says(chaka::Takeover::TakeOver, chaka::TakeoverReason::LowConfidence);
      else says(chaka::Takeover::Auto, chaka::TakeoverReason::PathClear);
      turn(200);
    }
    CHECK(turning);
    says(chaka::Takeover::Driver, chaka::TakeoverReason::NobodyTook);
    typed = "driver\n";
    turn();
    CHECK(sent.back().at == clock_ms && sent.back().car.driver == chaka::DriverRequest::Take);
    says(chaka::Takeover::Auto, chaka::TakeoverReason::PathClear);
    turn(1600);
    CHECK(!turning);
  }
}

// An obstacle does not wait for the next period of 100 ms to reach QNX, and the car tells it until QNX has heard of it.
static void an_obstacle_reaches_qnx_at_once() {
  constexpr uint32_t kAtOnceMs = 21;
  for (int phase = 0; phase < 100; phase += 7) {
    drive();
    turn(phase);
    const size_t before = sent.size();
    const uint8_t last = car.counter;
    const uint32_t seen = clock_ms;
    typed = "laser 100\nultra 100\n";
    turn(kAtOnceMs);
    CHECK(!turning);
    bool told = false;
    for (size_t i = before; i < sent.size(); ++i)
      told = told || (sent[i].at <= seen + kAtOnceMs && sent[i].car.laser_mm == 100 && (sent[i].car.flags & chaka::kObstacleCut));
    CHECK(told);
    typed = "laser 900\nultra 900\n";  // gone, and no decision that was on its way says that QNX knows
    for (int i = 0; i < 4; ++i) {
      turn(100);
      CHECK(sent.back().car.laser_mm == 900 && (sent.back().car.flags & chaka::kObstacleCut));
      says(chaka::Takeover::Auto, chaka::TakeoverReason::PathClear, last);
      turn(2);
      CHECK(!turning);
    }
    says(chaka::Takeover::Stop, chaka::TakeoverReason::Obstacle);
    turn(101);
    CHECK(!(sent.back().car.flags & chaka::kObstacleCut));
    says(chaka::Takeover::Auto, chaka::TakeoverReason::PathClear);
    turn(2);
    CHECK(turning);
  }
}

// The decisions stop arriving: the car asks for the driver, and says that nobody pressed, until somebody does.
static void a_car_that_asks_by_itself_says_so() {
  drive();
  turn(chaka::kMotorDecisionMs + 100);
  CHECK(sent.back().car.driver == chaka::DriverRequest::Take && (sent.back().car.flags & chaka::kAsksByItself));
  typed = "driver\n";
  turn();
  CHECK(sent.back().car.driver == chaka::DriverRequest::Take && !(sent.back().car.flags & chaka::kAsksByItself));
}

// The phone, with the last count of obstacles it heard, and with the last moment of the car or an older one.
static uint32_t in_view(const char* name) { return static_cast<uint32_t>(strtoul(view.c_str() + view.find(name) + 4, nullptr, 10)); }
static uint32_t heard() { return in_view("\"n\":"); }
static void phone(const char* text, uint32_t heard_ms) {
  remote::Message m;
  m.who = 5;
  const std::string said = *text == 'c' ? text + (" " + std::to_string(in_view("\"k\":"))) : text;
  snprintf(m.text, sizeof(m.text), "%s %lu", said.c_str(), static_cast<unsigned long>(heard_ms));
  air.push_back(m);
}
static void phone_leaves() {
  remote::Message m;
  m.who = 5, m.closed = true;
  air.push_back(m);
  turn();
}
static void phone_talks(const char* text, int ms) {
  for (int i = 0; i < ms; ++i) {
    if (clock_ms % 50 == 0) phone(text, heard());
    turn();
  }
}
// The finger on the brake says touched 2 when it is the only one down (remote_link.h).
static void in_gear(char gear) {
  typed = "source sim\n";
  says(chaka::Takeover::Driver, chaka::TakeoverReason::DriverTook);
  turn(2000);
  phone_talks("c 0 0 1 2 1", 500);
  phone((std::string("g ") + gear).c_str(), heard());
  phone_talks("c 0 0 1 2 1", 100);
  CHECK(chaka::gear_letter(manual.gear()) == gear);
}
static void in_d_by_hand() {
  typed = "source sim\n";
  says(chaka::Takeover::Driver, chaka::TakeoverReason::DriverTook);
  turn(2000);
  phone_talks("c 0 0 1 2 1", 500);
  phone("g D", heard());
  phone_talks("c 0 0 1 2 1", 100);
  CHECK(manual.gear() == chaka::Gear::D);
}

// HOLD keeps the brake by itself, so in P a thumb can be on the throttle and nothing shows it: the lever does not move then.
static void a_gear_with_the_throttle_pressed_is_refused() {
  for (const char* to : {"g R", "g D"}) {
    in_gear('P');
    phone_talks("c 60 0 1 1 1", 500);
    phone(to, heard());
    phone_talks("c 60 0 1 1 1", 100);
    CHECK(manual.gear() == chaka::Gear::P);
    for (int i = 0; i < 40; ++i) {  // in a gear that moves, the page lets HOLD go as soon as the throttle asks
      phone_talks("c 60 0 0 1 1", 50);
      CHECK(!turning);
    }
    phone_talks("c 0 0 1 2 1", 500);
    phone(to, heard());
    phone_talks("c 0 0 1 2 1", 100);
    CHECK(manual.gear() != chaka::Gear::P);
    phone_leaves();
  }
}

// The autopilot sets off about a second after the press: only if the phone that gave it the car is still there.
static void a_phone_that_left_gives_nothing() {
  for (const int stays : {0, 50, 200, 390, 800, 1000, 1500}) {  // at 390, it is lost right before the autopilot may drive
    in_d_by_hand();
    phone_talks("c 0 0 1 0 1", 600);
    says(chaka::Takeover::Driver, chaka::TakeoverReason::DriverTook);
    turn();
    phone("b", heard());
    turn();
    CHECK(sent.back().car.driver == chaka::DriverRequest::GiveBack);
    bool set_off = false;
    for (int ms = 0; ms < 4000; ++ms) {
      if (ms % 200 == 0 && ms < 800) says(chaka::Takeover::Driver, chaka::TakeoverReason::DriverTook);
      if (ms % 200 == 0 && ms >= 800) says(chaka::Takeover::Auto, chaka::TakeoverReason::PathClear);
      if (ms < stays && clock_ms % 50 == 0) phone(ms < 900 ? "c 0 0 1 0 1" : "c 0 0 0 0 1", heard());
      turn();
      set_off = set_off || turning;
    }
    CHECK(set_off == (stays >= 800));  // and once it drives, the phone may go
    if (!set_off) CHECK(sent.back().car.driver == chaka::DriverRequest::Take && (sent.back().car.flags & chaka::kAsksByItself));
    typed = "driver\n";
    turn(1600);
  }
}

// Letting the throttle go does not stop a car: with a phone at the controls, the autopilot gets it only with the brake on, by HOLD
// or by a finger. Each case presses, and QNX would say AUTO a second later.
static void the_autopilot_gets_only_a_braked_car() {
  enum What { NoBrake, Finger, Obstacle, LetsGo, kAll };
  for (const char gear : {'D', 'R', 'N', 'P'}) {
    for (const bool car_button : {false, true}) {
      for (int what = 0; what < kAll; ++what) {
        in_gear(gear);
        const char* talks = what == NoBrake ? "c 0 0 0 0 1" : what == Finger ? "c 0 0 1 2 1" : "c 0 0 1 0 1";
        if (what == Obstacle) typed = "laser 100\nultra 100\n";
        phone_talks(talks, 700);
        if (what == Obstacle) CHECK(in_view("\"b\":") == 3);  // HOLD does not hide it
        says(chaka::Takeover::Driver, chaka::TakeoverReason::DriverTook);
        turn();
        const size_t before = sent.size();
        const uint32_t pressed = clock_ms;
        if (car_button) typed = "driver\n";
        else phone("b", heard());
        uint32_t given = 0, set_off = 0;
        bool taken = false;
        for (int ms = 0; ms < 4000; ++ms) {
          if (ms == 800 && what == Finger) talks = "c 0 0 1 0 1";  // the finger goes, and HOLD keeps the brake
          if (ms == 1000 && what == Obstacle) typed = "laser 900\nultra 900\n";
          if (what == LetsGo && given != 0 && clock_ms - given == 100) talks = "c 0 0 0 0 1";  // before QNX says AUTO
          if (ms == 2200) talks = "c 0 0 0 0 1";  // the page lets HOLD go when it hears AUTO
          if (ms % 200 == 0 && ms < 2000) says(chaka::Takeover::Driver, chaka::TakeoverReason::DriverTook);
          if (ms % 200 == 0 && ms >= 2000) says(chaka::Takeover::Auto, chaka::TakeoverReason::PathClear);
          if (clock_ms % 50 == 0) phone(talks, heard());
          turn();
          if (turning && set_off == 0) set_off = clock_ms;
          if (given == 0)
            for (size_t i = before; i < sent.size(); ++i)
              if (sent[i].car.driver == chaka::DriverRequest::GiveBack) { given = sent[i].at; break; }
          if (given != 0 && sent.back().car.driver == chaka::DriverRequest::Take) taken = true;
        }
        if (what == Finger) CHECK(given - pressed >= 800 + chaka::kShowDriveMs && given - pressed <= 860 + chaka::kShowDriveMs && set_off > given);
        else if (what == LetsGo) CHECK(given != 0 && taken && set_off == 0);
        else CHECK(given == 0 && set_off == 0);
        if (what == NoBrake) CHECK(chaka::gear_letter(manual.gear()) == gear);  // not even the lever moves
        typed = "laser 900\nultra 900\ndriver\n";
        turn(1600);
        phone_leaves();
      }
    }
  }
}

// From R, N or P the lever goes to D first, and the car is asked for half a second later, if nothing happened meanwhile. QNX
// says AUTO as soon as it can, also when nobody gave it the car: it is the car who has to know.
static void the_lever_goes_to_d_before_the_car_is_given() {
  enum What { Nothing, Hold, CarButton, Again, Thumb, Finger, Obstacle, Gone, Fault, kAll };
  for (const char gear : {'R', 'N', 'P'}) {
    for (int what = 0; what < kAll; ++what) {
      for (const int at : {20, 240, 440}) {
        in_gear(gear);
        const char* talks = what == Hold || what == CarButton ? "c 0 50 1 0 1" : "c 0 0 1 0 1";  // HOLD, and the wheel turned
        phone_talks(talks, 500);
        says(chaka::Takeover::Driver, chaka::TakeoverReason::DriverTook);
        turn();
        const uint32_t pressed = clock_ms;
        if (what == CarButton) typed = "driver\n";
        else phone("b", heard());
        turn();
        CHECK(manual.gear() == chaka::Gear::D && sent.back().car.driver != chaka::DriverRequest::GiveBack);
        uint32_t given = 0, set_off = 0;
        const size_t before = sent.size();
        for (int ms = 0; ms < 4000; ++ms) {
          const bool fault = what == Fault && ms >= at;
          if (what == Again && ms == at) phone("b", heard());
          if (what == Thumb && ms >= at) talks = "c 100 0 0 1 1";
          if (what == Finger && ms >= at) talks = ms < at + 60 ? "c 0 0 1 2 1" : "c 0 0 1 0 1";
          if (what == Obstacle && ms == at) typed = "laser 100\nultra 100\n";
          if (what == Obstacle && ms == at + 300) typed = "laser 900\nultra 900\n";
          if (ms % 200 == 0 || (fault && ms == at)) {
            if (fault) says(chaka::Takeover::Driver, chaka::TakeoverReason::LowConfidence);
            else if (ms < 1000) says(chaka::Takeover::Driver, chaka::TakeoverReason::DriverTook);
            else says(chaka::Takeover::Auto, chaka::TakeoverReason::PathClear);
          }
          if (clock_ms % 50 == 0 && !(what == Gone && ms >= at - 100)) phone(talks, heard());
          if (what != Thumb && ms == 1050) talks = "c 0 0 0 0 1";  // the page lets both go as soon as the state is AUTO
          turn();
          if (turning && set_off == 0) set_off = clock_ms;
        }
        for (size_t i = before; i < sent.size(); ++i)
          if (sent[i].car.driver == chaka::DriverRequest::GiveBack && given == 0) given = sent[i].at;
        if (what <= CarButton) CHECK(given - pressed >= chaka::kShowDriveMs && given - pressed <= chaka::kShowDriveMs + 5 && set_off > given);
        else CHECK((given == 0 || what == Gone) && set_off == 0);  // a phone that went away later is missed after the press
        typed = "driver\n";
        turn(1600);
        phone_leaves();
      }
    }
  }
  for (const bool rolls : {true, false}) {  // with no phone, one press is enough, once the car stands still
    in_gear('R');
    phone_talks("c 100 0 0 1 1", 300);
    CHECK(turning);
    phone_leaves();
    turn(rolls ? 100 : chaka::kStandStillMs + 2);
    says(chaka::Takeover::Driver, chaka::TakeoverReason::DriverTook);
    typed = "driver\n";
    turn();
    CHECK(!turning && (sent.back().car.driver == chaka::DriverRequest::GiveBack) == !rolls);
    turn(1600);
  }
}

// An order is as old as what the phone had heard when it sent it, not as the moment in which loop() reads it.
static void an_order_that_waited_is_an_old_one() {
  for (const uint32_t waited : {0u, 100u, 250u, 390u}) {
    in_d_by_hand();
    const uint32_t then = clock_ms;
    phone_talks("c 0 0 0 0 1", static_cast<int>(waited));
    phone("c 100 0 0 1 1", then);
    turn();
    CHECK(turning);
    while (turning && clock_ms - then < 2000) turn();
    CHECK(clock_ms - then <= chaka::kRemoteLostMs + 1);
    turn(2000);
    CHECK(!turning);
  }
}

// Something in the middle of loop() takes its time, and the timer stops the wheels meanwhile: not one order turns them again.
static void a_loop_that_was_held_up_starts_nothing() {
  for (const uint32_t ms : {250u, 600u, 2000u}) {
    in_d_by_hand();
    phone_talks("c 100 0 0 1 1", 300);
    CHECK(turning);
    phone("c 0 0 0 0 1", heard());
    held_ms = ms;
    typed = "\n";
    turn();
    held_ms = 0;
    CHECK(!turning);
    for (int i = 0; i < 2000; ++i) {
      turn();
      if (turning) break;
    }
    CHECK(!turning);
  }
}

// What was sent to QNX since then: one GiveBack at least.
static bool gave_since(size_t before) {
  for (size_t i = before; i < sent.size(); ++i)
    if (sent[i].car.driver == chaka::DriverRequest::GiveBack) return true;
  return false;
}

// The finger on the brake at the press lifts, and its last message and the lift arrive in the same loop: it is still that finger.
static void a_finger_that_lifts_in_a_burst_still_gives() {
  for (const bool burst : {false, true}) {
    in_gear('D');
    phone_talks("c 0 0 1 2 1", 700);  // HOLD, and a finger alone on the brake
    says(chaka::Takeover::Driver, chaka::TakeoverReason::DriverTook);
    turn();
    const size_t before = sent.size();
    phone("b", heard());
    phone_talks("c 0 0 1 2 1", 300);
    CHECK(manual.giving());
    if (burst) {
      phone("c 0 0 1 2 1", heard());
      phone("c 0 0 1 0 1", heard());
      turn();
    }
    bool set_off = false;
    for (int ms = 0; ms < 3000; ++ms) {
      if (ms % 200 == 0 && ms < 1500) says(chaka::Takeover::Driver, chaka::TakeoverReason::DriverTook);
      if (ms % 200 == 0 && ms >= 1500) says(chaka::Takeover::Auto, chaka::TakeoverReason::PathClear);
      if (clock_ms % 50 == 0) phone(ms < 1600 ? "c 0 0 1 0 1" : "c 0 0 0 0 1", heard());
      turn();
      set_off = set_off || turning;
    }
    CHECK(gave_since(before) && set_off);
    typed = "laser 900\nultra 900\ndriver\n";
    turn(1600);
    phone_leaves();
  }
}

// QNX says DRIVER until auto_at and AUTO after it, for 4 s; the phone says what talks() gives at each moment. Whether the car was
// asked for, whether its wheels turned, and whether it was still being given after waits_until.
template <class Talks>
static void after_a_press(Talks talks, int auto_at, int waits_until, bool& given, bool& set_off, bool& waits) {
  const size_t before = sent.size();
  set_off = waits = false;
  for (int ms = 0; ms < 4000; ++ms) {
    if (ms % 200 == 0 && ms < auto_at) says(chaka::Takeover::Driver, chaka::TakeoverReason::DriverTook);
    if (ms % 200 == 0 && ms >= auto_at) says(chaka::Takeover::Auto, chaka::TakeoverReason::PathClear);
    if (clock_ms % 50 == 0) phone(talks(ms), heard());
    turn();
    set_off = set_off || turning;
    waits = waits || (ms >= waits_until && manual.giving());
  }
  given = gave_since(before);
}

// From R, the finger on the brake at the press is waited for. A thumb grabs the wheel 200 ms later, the brake finger leaves at
// 400 with HOLD kept, and the wheel is let go at 1500: that thumb was a hand, and it ended the giving at once. Whatever the page
// says of the finger at the press: 1, a finger somewhere, or 2, only the one on the brake.
static void a_hand_while_the_brake_finger_is_waited_for_keeps_the_car() {
  for (const char* finger : {"c 0 0 1 1 1", "c 0 0 1 2 1"}) {
    in_gear('R');
    phone_talks(finger, 700);
    says(chaka::Takeover::Driver, chaka::TakeoverReason::DriverTook);
    turn();
    phone("b", heard());
    bool given, set_off, waits;
    after_a_press([&](int ms) { return ms < 200 ? finger : ms < 1500 ? "c 0 40 1 1 1" : ms < 2700 ? "c 0 0 1 0 1" : "c 0 0 0 0 1"; },
                  2600, 300, given, set_off, waits);
    CHECK(!given && !set_off);
    CHECK(!waits);
    typed = "laser 900\nultra 900\ndriver\n";
    turn(1600);
    phone_leaves();
  }
}

// In D with HOLD, the left thumb rests on the wheel and a button is pressed, of the phone or of the car. That thumb is not the
// finger on the brake: nothing waits for it in silence, and the car is not given when it leaves.
static void a_thumb_on_the_wheel_with_hold_is_not_waited_for() {
  for (const bool car_button : {false, true}) {
    in_gear('D');
    phone_talks("c 0 0 1 1 1", 700);  // HOLD, and a thumb on the wheel
    says(chaka::Takeover::Driver, chaka::TakeoverReason::DriverTook);
    turn();
    if (car_button) typed = "driver\n";
    else phone("b", heard());
    bool given, set_off, waits;
    after_a_press([](int ms) { return ms < 1500 ? "c 0 0 1 1 1" : ms < 2700 ? "c 0 0 1 0 1" : "c 0 0 0 0 1"; }, 2600, 100, given, set_off,
                  waits);
    CHECK(!waits);
    CHECK(!given && !set_off);
    typed = "laser 900\nultra 900\ndriver\n";
    turn(1600);
    phone_leaves();
  }
}

// The phone that drives in D is quiet for 450 ms, and keeps its seat. The button of the car asks it for the brake all the same,
// and when it comes back without one the autopilot does not start.
static void the_button_of_the_car_asks_a_quiet_phone_for_the_brake() {
  in_gear('D');
  phone_talks("c 0 0 0 0 1", 700);
  says(chaka::Takeover::Driver, chaka::TakeoverReason::DriverTook);
  turn();
  turn(450);  // a Wi-Fi stall: nothing arrives
  CHECK(phones.driver() != chaka::Phones::kNobody && !manual.here(clock_ms));
  typed = "driver\n";
  bool given, set_off, waits;
  after_a_press([](int) { return "c 0 0 0 0 1"; }, 800, 0, given, set_off, waits);  // back, with no brake and no finger
  CHECK(!given && !set_off);
  typed = "laser 900\nultra 900\ndriver\n";
  turn(1600);
  phone_leaves();
}

// In D with HOLD, a button gives the car, and the phone that drives goes quiet right after it, keeping its seat. A brake that is
// not heard any more is a brake let go: the car is taken back as soon as the phone is lost, before QNX says AUTO, whichever
// button it was, and whether the phone stays away or comes back later without the brake.
static void a_phone_that_goes_quiet_after_a_press_lets_the_brake_go() {
  for (const bool car_button : {false, true}) {
    for (const int back_at : {-1, 1500}) {
      in_gear('D');
      phone_talks("c 0 0 1 0 1", 700);  // HOLD only
      says(chaka::Takeover::Driver, chaka::TakeoverReason::DriverTook);
      turn();
      const size_t before = sent.size();
      const uint32_t pressed = clock_ms;
      if (car_button) typed = "driver\n";
      else phone("b", heard());
      turn(5);
      CHECK(gave_since(before));
      uint32_t taken = 0;
      bool set_off = false;
      for (int ms = 0; ms < 3000; ++ms) {
        if (ms % 100 == 0 && ms < 800) says(chaka::Takeover::Driver, chaka::TakeoverReason::DriverTook);
        if (ms % 100 == 0 && ms >= 800) says(chaka::Takeover::Auto, chaka::TakeoverReason::PathClear);
        if (back_at >= 0 && ms >= back_at && clock_ms % 50 == 0) phone("c 0 0 0 0 1", heard());
        turn();
        set_off = set_off || turning;
        if (taken == 0 && sent.back().car.driver == chaka::DriverRequest::Take) taken = sent.back().at;
      }
      CHECK(phones.driver() != chaka::Phones::kNobody);  // the seat was kept all along
      CHECK(taken != 0 && taken - pressed <= chaka::kRemoteLostMs && !set_off);
      typed = "laser 900\nultra 900\ndriver\n";
      turn(1600);
      phone_leaves();
    }
  }
}

// Given with HOLD, a STOP comes before AUTO, the brake is let go during the STOP and then QNX says AUTO by itself: the car is taken
// back, because the brake has to stay until AUTO, and a STOP is not AUTO.
static void a_stop_before_auto_still_needs_the_brake() {
  in_gear('D');
  phone_talks("c 0 0 1 0 1", 700);  // HOLD only
  says(chaka::Takeover::Driver, chaka::TakeoverReason::DriverTook);
  turn();
  const size_t before = sent.size();
  phone("b", heard());
  turn();
  CHECK(gave_since(before));
  bool set_off = false, taken = false;
  const char* talks = "c 0 0 1 0 1";
  for (int ms = 0; ms < 3000; ++ms) {
    if (ms == 250) typed = "laser 100\nultra 100\n";
    if (ms == 800) typed = "laser 900\nultra 900\n";
    if (ms % 100 == 0 && ms < 300) says(chaka::Takeover::Driver, chaka::TakeoverReason::DriverTook);
    if (ms % 100 == 0 && ms >= 300 && ms < 1400) says(chaka::Takeover::Stop, chaka::TakeoverReason::Obstacle);
    if (ms == 500) talks = "c 0 0 0 0 1";  // the window loses the focus: HOLD goes
    if (ms % 100 == 0 && ms >= 1400) says(chaka::Takeover::Auto, chaka::TakeoverReason::PathClear);
    if (clock_ms % 50 == 0) phone(talks, heard());
    turn();
    set_off = set_off || turning;
    taken = taken || sent.back().car.driver == chaka::DriverRequest::Take;
  }
  CHECK(taken && !set_off);
  typed = "driver\n";
  turn(1600);
  phone_leaves();
}

// After nobody took over, the button of the phone only answers, with no brake: nothing takes that answer back at once.
static void the_answer_to_nobody_took_is_not_withdrawn() {
  in_gear('D');
  phone_talks("c 0 0 0 0 1", 700);
  says(chaka::Takeover::Driver, chaka::TakeoverReason::NobodyTook);
  turn();
  const size_t before = sent.size();
  phone("b", heard());
  phone_talks("c 0 0 0 0 1", 300);
  bool withdrawn = false;
  for (size_t i = before; i < sent.size(); ++i)
    withdrawn = withdrawn || sent[i].car.driver == chaka::DriverRequest::Take;
  CHECK(gave_since(before) && !withdrawn);
  typed = "driver\n";
  turn(1600);
  phone_leaves();
}

int main() {
  if (freopen("/dev/null", "w", stdout) == nullptr) return 2;  // what the car prints; the results go to stderr
  setup();
  a_press_together_with_driver_takes_the_car();
  an_obstacle_reaches_qnx_at_once();
  a_car_that_asks_by_itself_says_so();
  a_gear_with_the_throttle_pressed_is_refused();
  a_phone_that_left_gives_nothing();
  the_autopilot_gets_only_a_braked_car();
  a_finger_that_lifts_in_a_burst_still_gives();
  a_hand_while_the_brake_finger_is_waited_for_keeps_the_car();
  a_thumb_on_the_wheel_with_hold_is_not_waited_for();
  the_button_of_the_car_asks_a_quiet_phone_for_the_brake();
  a_phone_that_goes_quiet_after_a_press_lets_the_brake_go();
  a_stop_before_auto_still_needs_the_brake();
  the_answer_to_nobody_took_is_not_withdrawn();
  the_lever_goes_to_d_before_the_car_is_given();
  an_order_that_waited_is_an_old_one();
  a_loop_that_was_held_up_starts_nothing();
  fprintf(stderr, "test_loop: %d checks, %d failures\n", checks, failures);
  return failures != 0;
}
