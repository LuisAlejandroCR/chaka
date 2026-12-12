// test_takeover.cpp: host tests of the takeover guard's pure C files (no QNX needed). Two parts: the rule, one
// case per reason for AUTO, STOP and DRIVER, and the bytes, compared with the firmware's own code in chaka_core.
// Run with: make test
#include <cstdio>
#include <cstring>
#include <initializer_list>

#include "../takeover_frames.h"
#include "../takeover_limits.h"
#include "takeover_frames.h"

static int failures = 0, checks = 0;
#define CHECK(cond)                                                       \
    do {                                                                  \
        ++checks;                                                         \
        if (!(cond)) {                                                    \
            ++failures;                                                   \
            printf("FAIL %s:%d %s\n", __func__, __LINE__, #cond);         \
        }                                                                 \
    } while (0)

constexpr uint16_t kFar = 900, kNear = TAKEOVER_STOP_MM - 100;

// A car and an autopilot on the bench: every step sends both frames and lets 100 ms go by.
struct Bench {
    takeover_policy_t t;
    uint64_t now = 100000;
    car_status_t car{kFar, kFar, true, true, DRIVER_NONE, 0};
    pilot_status_t pilot{90, 0};
    bool car_talks = true, pilot_talks = true;

    Bench() { takeover_init(&t); }
    void step(int n = 1) {
        for (int i = 0; i < n; i++) {
            now += 100;
            car.counter++;
            pilot.counter++;
            if (car_talks) takeover_on_car(&t, &car, now);
            if (pilot_talks) takeover_on_pilot(&t, &pilot, now);
            takeover_decide(&t, now);
        }
    }
    bool says(takeover_decision_t d, takeover_reason_t r) {
        const takeover_verdict_t v = takeover_decide(&t, now);
        if (v.decision != d || v.reason != r)
            printf("  got %s (%s)\n", takeover_decision_name(v.decision), takeover_reason_name(v.reason));
        return v.decision == d && v.reason == r;
    }
    bool drives() { return says(TAKEOVER_AUTO, REASON_PATH_CLEAR); }
};

static Bench healthy() {
    Bench b;
    b.step(10);
    return b;
}

static void starts_with_the_driver() {
    takeover_policy_t t;
    takeover_init(&t);
    for (uint64_t now : {0ull, 1ull, 100000ull}) {  // a clock at zero must not look fresh
        const takeover_verdict_t v = takeover_decide(&t, now);
        CHECK(v.decision == TAKEOVER_DRIVER && v.reason == REASON_CAR_SILENT);
    }
}

static void auto_when_everything_is_fine() {
    Bench b;
    b.step(5);
    CHECK(b.says(TAKEOVER_DRIVER, REASON_CAR_SILENT));  // fine, but not for long enough yet
    b.step();
    CHECK(b.drives());
    b.car.laser_mm = b.car.ultrasonic_mm = 8190;        // nothing in range of either sensor is a clear path
    b.step();
    CHECK(b.drives());
    b.car.ultrasonic_mm = 3000;                         // beyond the laser's reach the two are not compared
    b.car.laser_mm = TAKEOVER_RANGE_MM;
    b.step();
    CHECK(b.drives());
}

static void stop_when_both_see_an_obstacle() {
    Bench b = healthy();
    b.car.laser_mm = b.car.ultrasonic_mm = kNear;
    b.step();
    CHECK(b.says(TAKEOVER_STOP, REASON_OBSTACLE));      // at once, no settling
    b.car.laser_mm = 20;                                // both near but far apart: still an obstacle
    b.car.ultrasonic_mm = TAKEOVER_STOP_MM - 1;
    b.step();
    CHECK(b.says(TAKEOVER_STOP, REASON_OBSTACLE));
    b.car.laser_mm = TAKEOVER_STOP_MM - 10;             // they agree and the nearest is inside the limit
    b.car.ultrasonic_mm = TAKEOVER_STOP_MM + 10;
    b.step();
    CHECK(b.says(TAKEOVER_STOP, REASON_OBSTACLE));
    b.pilot.confidence_pct = 5;                         // an unsure or silent autopilot does not cancel the stop
    b.pilot_talks = false;
    b.step(10);
    CHECK(b.says(TAKEOVER_STOP, REASON_OBSTACLE));

    b = healthy();
    b.car.laser_mm = b.car.ultrasonic_mm = TAKEOVER_STOP_MM;
    b.step();
    CHECK(b.drives());                                  // exactly at the limit is not closer than the limit
}

static void driver_when_sensors_disagree() {
    Bench b = healthy();
    b.car.ultrasonic_mm = kNear;                        // glass: the laser goes through, the ultrasound does not
    b.step();
    CHECK(b.says(TAKEOVER_DRIVER, REASON_SENSORS_DISAGREE));
    b.car.laser_mm = 600;
    b.car.ultrasonic_mm = 600 + TAKEOVER_AGREE_MM;
    b.step(6);
    CHECK(b.drives());
    b.car.ultrasonic_mm++;
    b.step();
    CHECK(b.says(TAKEOVER_DRIVER, REASON_SENSORS_DISAGREE));
}

static void driver_when_a_sensor_is_missing() {
    for (int which = 0; which < 3; which++) {
        Bench b = healthy();
        b.car.laser_valid = which == 1;
        b.car.ultrasonic_valid = which == 0;
        b.step();
        CHECK(b.says(TAKEOVER_DRIVER, REASON_SENSOR_MISSING));
    }
}

static void driver_when_confidence_is_low() {
    Bench b = healthy();
    b.pilot.confidence_pct = TAKEOVER_CONFIDENCE - 1;
    b.step();
    CHECK(b.says(TAKEOVER_DRIVER, REASON_LOW_CONFIDENCE));
    b.pilot.confidence_pct = TAKEOVER_CONFIDENCE;
    b.step(6);
    CHECK(b.drives());
}

static void driver_when_someone_goes_silent() {
    Bench b = healthy();
    b.pilot_talks = false;
    b.step(4);
    CHECK(b.drives());
    b.step();
    CHECK(b.says(TAKEOVER_DRIVER, REASON_PILOT_SILENT));
    b = healthy();
    b.car_talks = false;
    b.step(5);
    CHECK(b.says(TAKEOVER_DRIVER, REASON_CAR_SILENT));

    b = healthy();                                      // a frozen sender repeats its counter: not alive
    for (int i = 0; i < 5; i++) {
        b.now += 100;
        b.pilot.counter++;
        takeover_on_pilot(&b.t, &b.pilot, b.now);
        CHECK(!takeover_on_car(&b.t, &b.car, b.now));
    }
    CHECK(b.says(TAKEOVER_DRIVER, REASON_CAR_SILENT));
}

static void deadline_pulse_loses_to_a_newer_frame() {
    Bench b = healthy();
    CHECK(!takeover_on_deadline(&b.t.car, b.now + TAKEOVER_SILENCE_MS - 1));
    CHECK(b.drives());
    CHECK(takeover_on_deadline(&b.t.car, b.now + TAKEOVER_SILENCE_MS));
    CHECK(!b.t.car.fresh && b.t.pilot.fresh);
    CHECK(b.says(TAKEOVER_DRIVER, REASON_CAR_SILENT));
}

static void driver_keeps_control_until_giving_it_back() {
    Bench b = healthy();
    b.car.driver = DRIVER_TAKE;
    b.step();
    CHECK(b.says(TAKEOVER_DRIVER, REASON_DRIVER_TOOK));
    b.car.laser_mm = b.car.ultrasonic_mm = kNear;       // the human drives, even towards an obstacle
    b.step();
    CHECK(b.says(TAKEOVER_DRIVER, REASON_DRIVER_TOOK));
    b.car.laser_mm = b.car.ultrasonic_mm = kFar;
    b.car.driver = DRIVER_NONE;                         // the car box restarted: the driver still has control
    b.step(20);
    CHECK(b.says(TAKEOVER_DRIVER, REASON_DRIVER_TOOK));
    b.car_talks = false;
    b.step(20);
    b.car_talks = true;
    b.step(20);
    CHECK(b.says(TAKEOVER_DRIVER, REASON_DRIVER_TOOK));
    b.car.driver = DRIVER_GIVE_BACK;
    b.step(5);
    CHECK(b.says(TAKEOVER_DRIVER, REASON_DRIVER_TOOK));  // and the autopilot still waits for things to settle
    b.step();
    CHECK(b.drives());
}

static void autopilot_returns_only_when_things_settle() {
    Bench b = healthy();
    for (int i = 0; i < 10; i++) {                      // a reading that flickers never gives the car back
        b.car.ultrasonic_mm = i % 2 ? kFar : kNear;
        b.step();
        CHECK(b.says(TAKEOVER_DRIVER, REASON_SENSORS_DISAGREE));
    }
    b.step(4);
    CHECK(b.says(TAKEOVER_DRIVER, REASON_SENSORS_DISAGREE));
    b.step();
    CHECK(b.drives());
}

static can_frame_t from_firmware(const chaka::CanFrame &in) {
    can_frame_t f{in.id, in.extended, in.remote, in.dlc, {}};
    memcpy(f.data, in.data, 8);
    return f;
}

static void reads_the_frames_of_the_firmware() {
    chaka::CarStatus in;
    in.laser_mm = 0x1234;
    in.ultrasonic_mm = 0xABCD;
    in.flags = chaka::kLaserValid;
    in.driver = chaka::DriverRequest::GiveBack;
    in.counter = 77;
    can_frame_t f = from_firmware(chaka::pack(in));
    car_status_t car;
    CHECK(takeover_read_car(&f, &car));
    CHECK(car.laser_mm == 0x1234 && car.ultrasonic_mm == 0xABCD && car.laser_valid && !car.ultrasonic_valid);
    CHECK(car.driver == DRIVER_GIVE_BACK && car.counter == 77);
    f.data[4] = chaka::kUltrasonicValid | chaka::kFromSensors;
    CHECK(takeover_read_car(&f, &car) && !car.laser_valid && car.ultrasonic_valid);
    f.data[5] = 3;
    CHECK(!takeover_read_car(&f, &car));
    f.data[5] = 0;
    f.dlc = 6;
    CHECK(!takeover_read_car(&f, &car));
    f.dlc = 7;
    f.extended = true;
    CHECK(!takeover_read_car(&f, &car));

    chaka::PilotStatus p;
    p.confidence_pct = 100;
    p.counter = 255;
    f = from_firmware(chaka::pack(p));
    pilot_status_t pilot;
    CHECK(takeover_read_pilot(&f, &pilot) && pilot.confidence_pct == 100 && pilot.counter == 255);
    CHECK(!takeover_read_car(&f, &car));
    f.data[0] = 101;
    CHECK(!takeover_read_pilot(&f, &pilot));
}

static void firmware_reads_the_decision() {
    for (int d = TAKEOVER_DRIVER; d <= TAKEOVER_STOP; d++) {
        for (int r = REASON_DRIVER_TOOK; r <= REASON_PATH_CLEAR; r++) {
            const takeover_verdict_t v{static_cast<takeover_decision_t>(d), static_cast<takeover_reason_t>(r)};
            const can_frame_t f = takeover_decision_frame(v, 9);
            chaka::CanFrame out;
            out.id = f.id;
            out.dlc = f.dlc;
            memcpy(out.data, f.data, 8);
            chaka::TakeoverDecision seen;
            CHECK(chaka::unpack(out, seen) && seen.counter == 9);
            // Same words on both sides: what QNX prints is what the box says.
            CHECK(strcmp(chaka::takeover_name(seen.decision), takeover_decision_name(v.decision)) == 0);
            CHECK(strcmp(chaka::takeover_reason_name(seen.reason), takeover_reason_name(v.reason)) == 0);
        }
    }
}

int main() {
    starts_with_the_driver();
    auto_when_everything_is_fine();
    stop_when_both_see_an_obstacle();
    driver_when_sensors_disagree();
    driver_when_a_sensor_is_missing();
    driver_when_confidence_is_low();
    driver_when_someone_goes_silent();
    deadline_pulse_loses_to_a_newer_frame();
    driver_keeps_control_until_giving_it_back();
    autopilot_returns_only_when_things_settle();
    reads_the_frames_of_the_firmware();
    firmware_reads_the_decision();
    printf("test_takeover: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
