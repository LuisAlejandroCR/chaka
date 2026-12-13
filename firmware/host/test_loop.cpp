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

uint32_t millis() { return clock_ms; }
uint32_t micros() { return clock_ms * 1000; }
void delay(uint32_t) {}
HostSerial Serial;
HostEsp ESP;
int HostSerial::available() { return static_cast<int>(typed.size()); }
int HostSerial::read() {
  const char c = typed[0];
  typed.erase(0, 1);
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
namespace remote {  // no phone
bool begin() { return false; }
void print_address() {}
bool receive(Message&) { return false; }
void publish(const char*, int) {}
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
  turn(1500);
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

int main() {
  if (freopen("/dev/null", "w", stdout) == nullptr) return 2;  // what the car prints; the results go to stderr
  setup();
  a_press_together_with_driver_takes_the_car();
  an_obstacle_reaches_qnx_at_once();
  a_car_that_asks_by_itself_says_so();
  fprintf(stderr, "test_loop: %d checks, %d failures\n", checks, failures);
  return failures != 0;
}
