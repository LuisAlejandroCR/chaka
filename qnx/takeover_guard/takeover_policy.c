// takeover_policy.c: the rule itself (see takeover_policy.h). takeover_decide() is the one place in chaka where
// "may the autopilot drive?" is answered; the bridge, the gateway and its screen only repeat the answer.
// Taking the car away from the autopilot is immediate; giving it back needs everything fine for a while, and a person.
#include "takeover_policy.h"

#include <string.h>

#include "takeover_limits.h"

static takeover_verdict_t answer(takeover_decision_t d, takeover_reason_t why) { return (takeover_verdict_t){d, why}; }

void takeover_init(takeover_policy_t *t) {
    memset(t, 0, sizeof *t);
    t->driver_has_control = true;
    t->agreeing = true;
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
    takeover_decide(t, now_ms);
    return true;
}

static unsigned in_range(uint16_t mm) { return mm < TAKEOVER_RANGE_MM ? mm : TAKEOVER_RANGE_MM; }

// An obstacle that comes or goes makes the sensors disagree for a moment; a broken one, or glass, for longer. The time
// adds up, so a sensor that flickers gets there too: only TAKEOVER_SETTLE_MS of agreement in a row clears it.
static bool disagreed_for_long(takeover_policy_t *t, bool agree, uint64_t now_ms) {
    if (agree != t->agreeing) {
        const uint64_t lasted_ms = now_ms - t->agreeing_since_ms;
        if (agree) t->disagreed_ms += lasted_ms;
        else if (lasted_ms >= TAKEOVER_SETTLE_MS) t->disagreed_ms = 0;
        t->agreeing = agree;
        t->agreeing_since_ms = now_ms;
    }
    return !agree && t->disagreed_ms + (now_ms - t->agreeing_since_ms) >= TAKEOVER_DISAGREE_MS;
}

// The order matters: every fault comes before the obstacle. The wheels stand still either way, but STOP ends by itself,
// so a fault answered with STOP would be forgotten when the obstacle leaves. While the human drives there is no STOP,
// not even towards an obstacle, and whatever is wrong is the reason: that keeps the button from giving the car back.
static takeover_verdict_t judge(takeover_policy_t *t, uint64_t now_ms) {
    if (!alive(&t->car, now_ms)) return answer(TAKEOVER_DRIVER, REASON_CAR_SILENT);
    if (!t->last_car.laser_valid || !t->last_car.ultrasonic_valid) return answer(TAKEOVER_DRIVER, REASON_SENSOR_MISSING);

    const unsigned laser = in_range(t->last_car.laser_mm), ultrasonic = in_range(t->last_car.ultrasonic_mm);
    const unsigned nearest = laser < ultrasonic ? laser : ultrasonic;
    const unsigned farthest = laser < ultrasonic ? ultrasonic : laser;
    // Both inside the limit agree on what matters, however far apart: 20 and 290 mm is an obstacle.
    const bool agree = farthest - nearest <= TAKEOVER_AGREE_MM || farthest < TAKEOVER_STOP_MM;
    if (disagreed_for_long(t, agree, now_ms) || (!agree && t->driver_has_control))
        return answer(TAKEOVER_DRIVER, REASON_SENSORS_DISAGREE);
    if (!alive(&t->pilot, now_ms)) return answer(TAKEOVER_DRIVER, REASON_PILOT_SILENT);
    if (t->last_pilot.confidence_pct < TAKEOVER_CONFIDENCE) return answer(TAKEOVER_DRIVER, REASON_LOW_CONFIDENCE);
    if (t->driver_has_control) return answer(TAKEOVER_DRIVER, REASON_DRIVER_TOOK);

    // As close as the nearest one says: 290 and 310 mm is an obstacle, not a clear path. And while they disagree, at any
    // distance, the car brakes at once: it may be an obstacle that only one of them sees yet.
    if (!agree || nearest < TAKEOVER_STOP_MM) return answer(TAKEOVER_STOP, REASON_OBSTACLE);
    return answer(TAKEOVER_AUTO, REASON_PATH_CLEAR);
}

static bool settled(const takeover_policy_t *t, uint64_t now_ms) {
    return t->settling && now_ms - t->settling_since_ms >= TAKEOVER_SETTLE_MS;
}

bool takeover_on_car(takeover_policy_t *t, const car_status_t *car, uint64_t now_ms) {
    if (!sign_of_life(&t->car, car->counter, now_ms)) return false;
    t->last_car = *car;
    const bool pressed = car->driver == DRIVER_GIVE_BACK && !t->give_back_spent;
    t->give_back_spent = car->driver == DRIVER_GIVE_BACK;
    // Two quick presses are a driver who thought better of it. The car says TAKE for the second one, unless it has not
    // heard yet that the first one could count; only here is that known for sure.
    const bool undo = pressed && !t->driver_has_control && now_ms - t->given_back_ms < TAKEOVER_UNDO_MS;
    // Latched here and not in the car: a car that restarts says NONE, and that must not give the control back.
    if (car->driver == DRIVER_TAKE || undo) {
        t->driver_has_control = true;
        // A STOP becomes DRIVER at once. A fault stays the reason until the button works again: the car relies on that.
        if (t->refused.decision != TAKEOVER_DRIVER) t->refused = answer(TAKEOVER_DRIVER, REASON_DRIVER_TOOK);
    }
    if (pressed && !undo && t->driver_has_control && settled(t, now_ms) && judge(t, now_ms).reason == REASON_DRIVER_TOOK) {
        t->driver_has_control = false;
        t->refused = answer(TAKEOVER_DRIVER, REASON_DRIVER_TOOK);
        t->given_back_ms = now_ms;
        t->settling_since_ms = now_ms;  // the autopilot still waits for a while of its own
    }
    takeover_decide(t, now_ms);
    return true;
}

takeover_verdict_t takeover_decide(takeover_policy_t *t, uint64_t now_ms) {
    const takeover_verdict_t v = judge(t, now_ms);
    if (v.decision == TAKEOVER_DRIVER) t->driver_has_control = true;
    if (v.reason != REASON_PATH_CLEAR && v.reason != REASON_DRIVER_TOOK) {
        t->settling = false;
        t->refused = v;
        return v;
    }
    if (!t->settling) {
        t->settling = true;
        t->settling_since_ms = now_ms;
    }
    return settled(t, now_ms) ? v : t->refused;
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
