// motors.cpp: L298N outputs of the car: direction on IN1 to IN4, speed as PWM on ENA and ENB (see motors.h).
// Both inputs of a channel low means stopped, whatever its enable pin does.
#include "motors.h"

#include <Arduino.h>
#include <esp_timer.h>

#include "pins.h"

namespace motors {
namespace {

constexpr uint32_t kPwmHz = 1000;  // a first guess: small motors tend to start more easily with a slow PWM
constexpr uint8_t kPwmBits = 8;
constexpr uint32_t kLoopLostMs = 200;
constexpr uint64_t kCheckUs = 50000;

struct Channel {
  int forward, backward, enable;
  uint8_t pwm;
  uint32_t duty;
};
Channel left{pins::BENCH_MOTOR_IN1, pins::BENCH_MOTOR_IN2, pins::BENCH_MOTOR_ENA, 0, 0};
Channel right{pins::BENCH_MOTOR_IN3, pins::BENCH_MOTOR_IN4, pins::BENCH_MOTOR_ENB, 1, 0};

volatile uint32_t last_call_ms = 0;
bool guarded = false;  // the timer below is running; without it the motors stay off

void stop_wheels() {
  for (const Channel* c : {&left, &right}) {
    digitalWrite(c->forward, LOW);
    digitalWrite(c->backward, LOW);
  }
}

void check_loop(void*) {
  const uint32_t last = last_call_ms;  // read before the clock: loop() runs on the other core
  if (millis() - last > kLoopLostMs) stop_wheels();
}

void set(Channel& c, uint8_t pct) {
  const uint32_t duty = static_cast<uint32_t>(pct) * 255 / 100;
  if (duty == 0) digitalWrite(c.forward, LOW);
  if (duty != c.duty) {
    ledcWrite(c.pwm, duty);
    c.duty = duty;
  }
  if (duty != 0) digitalWrite(c.forward, HIGH);
}

}  // namespace

void begin() {
  for (const Channel* c : {&left, &right}) {
    for (const int pin : {c->enable, c->forward, c->backward}) {
      digitalWrite(pin, LOW);
      pinMode(pin, OUTPUT);
    }
  }
  for (const Channel* c : {&left, &right}) {
    ledcSetup(c->pwm, kPwmHz, kPwmBits);
    ledcWrite(c->pwm, 0);
    ledcAttachPin(c->enable, c->pwm);
  }
  esp_timer_create_args_t args = {};
  args.callback = check_loop;
  args.name = "motors";
  esp_timer_handle_t timer = nullptr;
  guarded = esp_timer_create(&args, &timer) == ESP_OK && esp_timer_start_periodic(timer, kCheckUs) == ESP_OK;
}

void drive(uint8_t left_pct, uint8_t right_pct) {
  if (!guarded) return;
  last_call_ms = millis();
  set(left, left_pct);
  set(right, right_pct);
}

}  // namespace motors
