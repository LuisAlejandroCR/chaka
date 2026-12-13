// takeover_policy.c: the rule itself (see takeover_policy.h). takeover_decide() is the one place in chaka where
// "may the autopilot drive?" is answered; the bridge, the gateway and its screen only repeat the answer.
// Taking the car away from the autopilot is immediate; giving it back needs everything fine for a while, and a person.
#include "takeover_policy.h"

#include <string.h>

#include "takeover_limits.h"

static takeover_verdict_t answer(takeover_decision_t d, takeover_reason_t why) { return (takeover_verdict_t){d, why}; }

// From here on the car has to be heard without a GIVE_BACK first: one it was already repeating is not a press.
static void driver_takes(takeover_policy_t *t) {
    t->driver_has_control = true;
    t->give_back_spent = true;
}

void takeover_init(takeover_policy_t *t) {
    memset(t, 0, sizeof *t);
    driver_takes(t);
    t->refused = answer(TAKEOVER_DRIVER, REASON_CAR_SILENT);
}

static bool window_over(const takeover_sender_t *s, uint64_t now_ms) {
    return now_ms - s->at_ms >= TAKEOVER_SILENCE_MS;
}

static bool alive(const takeover_sender_t *s, uint64_t now_ms) { return s->fresh && !window_over(s, now_ms); }

static bool sign_of_life(takeover_sender_t *s, uint8_t counter, uint64_t now_ms) {
    if (s->heard && counter == s->counter) return false;
    *s = (takeover_sender_t){.heard = true, .fresh = true, .counter = counter, .at_ms = now_ms};
    return true;
}

bool takeover_on_deadline(takeover_sender_t *sender, uint64_t now_ms) {
    if (!window_over(sender, now_ms)) return false;
    sender->fresh = false;
    return true;
}

bool takeover_on_pilot(takeover_policy_t *t, const pilot_status_t *pilot, uint64_t now_ms) {
    if (!sign_of_life(&t->pilot, pilot->counter, now_ms)) return false;
    t->last_pilot = *pilot;
    return true;
}

static unsigned in_range(uint16_t mm) { return mm < TAKEOVER_RANGE_MM ? mm : TAKEOVER_RANGE_MM; }

static bool one_sided_for_long(takeover_policy_t *t, uint64_t now_ms) {
    if (!t->one_sided) {
        t->one_sided = true;
        t->one_sided_since_ms = now_ms;
    }
    return now_ms - t->one_sided_since_ms >= TAKEOVER_ONE_SIDED_MS;
}

// The order matters: first whether there is anything to believe, then the obstacle (which also stops an autopilot that
// is silent or unsure), and the autopilot's own claims last. While the human drives there is no STOP, not even towards
// an obstacle, and whatever is wrong is the reason: that is what keeps the button from giving the car back.
static takeover_verdict_t judge(takeover_policy_t *t, uint64_t now_ms) {
    if (!alive(&t->car, now_ms)) return answer(TAKEOVER_DRIVER, REASON_CAR_SILENT);
    if (!t->last_car.laser_valid || !t->last_car.ultrasonic_valid) return answer(TAKEOVER_DRIVER, REASON_SENSOR_MISSING);

    const unsigned laser = in_range(t->last_car.laser_mm), ultrasonic = in_range(t->last_car.ultrasonic_mm);
    const unsigned nearest = laser < ultrasonic ? laser : ultrasonic;
    const unsigned farthest = laser < ultrasonic ? ultrasonic : laser;
    const bool agree = farthest - nearest <= TAKEOVER_AGREE_MM;
    // Two sensors that agree are as close as the nearest one says: 290 and 310 mm is an obstacle, not a clear path.
    const bool obstacle = farthest < TAKEOVER_STOP_MM || (agree && nearest < TAKEOVER_STOP_MM);
    if (obstacle) {
        t->one_sided = false;
        if (!t->driver_has_control) return answer(TAKEOVER_STOP, REASON_OBSTACLE);
    } else if (!agree) {
        // Something that comes or goes reaches one sensor before the other: brake, and give the other one a moment.
        if (!t->driver_has_control && nearest < TAKEOVER_STOP_MM && !one_sided_for_long(t, now_ms))
            return answer(TAKEOVER_STOP, REASON_OBSTACLE);
        return answer(TAKEOVER_DRIVER, REASON_SENSORS_DISAGREE);
    }

    if (!alive(&t->pilot, now_ms)) return answer(TAKEOVER_DRIVER, REASON_PILOT_SILENT);
    if (t->last_pilot.confidence_pct < TAKEOVER_CONFIDENCE) return answer(TAKEOVER_DRIVER, REASON_LOW_CONFIDENCE);
    if (t->driver_has_control) return answer(TAKEOVER_DRIVER, REASON_DRIVER_TOOK);
    return answer(TAKEOVER_AUTO, REASON_PATH_CLEAR);
}

static bool settled(const takeover_policy_t *t, uint64_t now_ms) {
    return t->settling && now_ms - t->settling_since_ms >= TAKEOVER_SETTLE_MS;
}

bool takeover_on_car(takeover_policy_t *t, const car_status_t *car, uint64_t now_ms) {
    if (!sign_of_life(&t->car, car->counter, now_ms)) return false;
    t->last_car = *car;
    // Latched here and not in the car: a car that restarts says NONE, and that must not give the control back.
    if (car->driver == DRIVER_TAKE) {
        driver_takes(t);
        t->refused = answer(TAKEOVER_DRIVER, REASON_DRIVER_TOOK);
    }
    const bool pressed = car->driver == DRIVER_GIVE_BACK && !t->give_back_spent;
    t->give_back_spent = car->driver == DRIVER_GIVE_BACK;
    if (pressed && t->driver_has_control && settled(t, now_ms) && judge(t, now_ms).reason == REASON_DRIVER_TOOK) {
        t->driver_has_control = false;
        t->refused = answer(TAKEOVER_DRIVER, REASON_DRIVER_TOOK);
        t->settling_since_ms = now_ms;  // the autopilot still waits for a while of its own
    }
    return true;
}

takeover_verdict_t takeover_decide(takeover_policy_t *t, uint64_t now_ms) {
    const takeover_verdict_t v = judge(t, now_ms);
    if (v.decision == TAKEOVER_DRIVER && !t->driver_has_control) driver_takes(t);
    if (v.reason != REASON_PATH_CLEAR && v.reason != REASON_DRIVER_TOOK) {
        t->settling = false;
        t->refused = v;
        return v;
    }
    if (!t->settling) {
        t->settling = true;
        t->settling_since_ms = now_ms;
    }
    if (!settled(t, now_ms)) return t->refused;
    t->one_sided = false;
    return v;
}

const char *takeover_decision_name(takeover_decision_t d) {
    switch (d) {
        case TAKEOVER_DRIVER: return "DRIVER";
        case TAKEOVER_AUTO: return "AUTO";
        case TAKEOVER_STOP: return "STOP";
    }
    return "unknown";
}

const char *takeover_reason_name(takeover_reason_t r) {
    switch (r) {
        case REASON_DRIVER_TOOK: return "driver took over";
        case REASON_CAR_SILENT: return "car silent";
        case REASON_SENSOR_MISSING: return "sensor missing";
        case REASON_SENSORS_DISAGREE: return "sensors disagree";
        case REASON_PILOT_SILENT: return "pilot silent";
        case REASON_LOW_CONFIDENCE: return "low confidence";
        case REASON_OBSTACLE: return "obstacle ahead";
        case REASON_PATH_CLEAR: return "path clear";
    }
    return "unknown";
}
