// speaker.cpp: tones and spoken phrases on the MAX98357A through the legacy I2S driver of Arduino-ESP32 2.0.x.
// One request at a time from a small queue; each opens I2S, writes the sound plus a tail of silence (the DMA ring
// would otherwise cut the end into a click), then uninstalls the driver and drives the pins low again.
#include "speaker.h"

#include <Arduino.h>
#include <driver/i2s.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>
#include <math.h>

#include <atomic>

#include "pins.h"
#include "screen_task.h"
#include "voice_clips.h"

namespace speaker {
namespace {

constexpr uint8_t kPhrases = sizeof(kVoiceClips) / sizeof(kVoiceClips[0]);
static_assert(kPhrases == chaka::kAnnounceCount - 1, "one phrase per announcement, except TAKE OVER: it still has only a tone");

constexpr i2s_port_t kPort = I2S_NUM_1;
constexpr uint32_t kRate = kVoiceRate;  // tones use the same rate as the clips
constexpr int16_t kToneAmp = 6000;
constexpr size_t kBlock = 256;  // frames per write
constexpr int kFrameWaitMs = 150;  // a frame of the screen takes up to 70 ms

struct Step {
  uint16_t hz;  // 0 = silence
  uint16_t ms;
};

// Rising = AUTO, low = STOP, two equal = DRIVER, single mid = unsure, falling triple = lost. TAKE OVER is three quick high
// notes; once it asks harder, and when it insists, four quicker ones a fifth above. Both are short: the picture waits.
const Step kCueAuto[] = {{660, 80}, {0, 25}, {990, 120}};
const Step kCueStop[] = {{330, 260}};
const Step kCueDriver[] = {{770, 110}, {0, 60}, {770, 110}};
const Step kCueUnsure[] = {{550, 140}};
const Step kCueLost[] = {{880, 90}, {0, 25}, {660, 90}, {0, 25}, {440, 160}};

const Step kCueTakeOver[] = {{1047, 70}, {0, 30}, {1047, 70}, {0, 30}, {1047, 70}};
const Step kCueHarder[] = {{1568, 45}, {0, 25}, {1568, 45}, {0, 25}, {1568, 45}, {0, 25}, {1568, 45}};
constexpr uint32_t kAlarmPollMs = 20;

struct Request {
  bool voice;
  chaka::Announce state;
};

QueueHandle_t queue = nullptr;
volatile bool muted_ = false;
std::atomic<bool> busy_{false};  // written by the task alone
volatile int tail_ms_ = 128;  // silence after each sound; under 96 the DMA ring would cut its end
int64_t last_write_us = 0;
uint32_t worst_gap_us = 0;  // between two writes: over 96 ms the DMA ran dry and the sound broke
int16_t buf[kBlock * 2];  // stereo frames, only touched by the task

bool open_i2s() {
  i2s_config_t cfg = {};
  cfg.mode = static_cast<i2s_mode_t>(I2S_MODE_MASTER | I2S_MODE_TX);
  cfg.sample_rate = kRate;
  cfg.bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT;
  cfg.channel_format = I2S_CHANNEL_FMT_RIGHT_LEFT;
  cfg.communication_format = I2S_COMM_FORMAT_STAND_I2S;
  cfg.dma_buf_count = 6;
  cfg.dma_buf_len = 256;
  cfg.tx_desc_auto_clear = true;
  if (i2s_driver_install(kPort, &cfg, 0, nullptr) != ESP_OK) return false;
  i2s_pin_config_t pc = {};
  pc.mck_io_num = I2S_PIN_NO_CHANGE;
  pc.bck_io_num = pins::AMP_BCLK;
  pc.ws_io_num = pins::AMP_LRC;
  pc.data_out_num = pins::AMP_DIN;
  pc.data_in_num = I2S_PIN_NO_CHANGE;
  if (i2s_set_pin(kPort, &pc) != ESP_OK) {
    i2s_driver_uninstall(kPort);
    return false;
  }
  return true;
}

chaka::Alarm wanted() { return muted_ ? chaka::Alarm::Quiet : alarm.load(); }

// Whether the alarm started or ended after a sound did: that sound is old.
bool cut_short(chaka::Alarm before) { return (before == chaka::Alarm::Quiet) != (wanted() == chaka::Alarm::Quiet); }

void write_frames(size_t frames) {
  size_t written = 0;
  i2s_write(kPort, buf, frames * 2 * sizeof(int16_t), &written, portMAX_DELAY);
  const int64_t now = esp_timer_get_time();
  if (last_write_us != 0 && now - last_write_us > worst_gap_us) worst_gap_us = static_cast<uint32_t>(now - last_write_us);
  last_write_us = now;
}

void close_i2s() {
  memset(buf, 0, sizeof(buf));
  // The silence pushes the last sound out of the DMA.
  for (int left = static_cast<int>(kRate) * tail_ms_ / 1000; left > 0; left -= static_cast<int>(kBlock)) write_frames(kBlock);
  i2s_driver_uninstall(kPort);
  pins_low();
}

void play_steps(const Step* steps, size_t count, chaka::Alarm before) {
  const uint32_t fade = kRate / 200;  // 5 ms ramps: no click at the edges
  for (size_t k = 0; k < count; ++k) {
    uint32_t total = kRate * steps[k].ms / 1000;
    const float step = 2.0f * static_cast<float>(M_PI) * steps[k].hz / kRate;
    float phase = 0;
    uint32_t done = 0;
    while (done < total) {
      if (cut_short(before)) {  // down its ramp, and nothing after it
        count = 0;
        if (done == 0) return;
        if (total - done > fade) total = done + fade;
      }
      size_t f = 0;
      for (; f < kBlock && done < total; ++f, ++done) {
        float env = 1.0f;
        if (done < fade) env = static_cast<float>(done) / fade;
        else if (total - done < fade) env = static_cast<float>(total - done) / fade;
        const int16_t v = steps[k].hz == 0 ? 0 : static_cast<int16_t>(sinf(phase) * kToneAmp * env);
        phase += step;
        buf[f * 2] = buf[f * 2 + 1] = v;
      }
      write_frames(f);
    }
  }
}

void play_clip(const VoiceClip& c, chaka::Alarm before) {
  size_t done = 0;
  while (done < c.samples && !cut_short(before)) {
    size_t f = 0;
    for (; f < kBlock && done < c.samples; ++f, ++done) buf[f * 2] = buf[f * 2 + 1] = c.pcm[done];
    write_frames(f);
  }
}

void play(const Request& r) {
  last_write_us = 0;
  worst_gap_us = 0;
  const int64_t start = esp_timer_get_time();
  if (!open_i2s()) {
    pins_low();
    Serial.println("speaker: i2s FAILED");
    return;
  }
  const chaka::Alarm before = wanted();
  const uint8_t i = static_cast<uint8_t>(r.state);
  if (r.voice && i < kPhrases) {
    play_clip(kVoiceClips[i], before);
  } else {
    switch (r.state) {
      case chaka::Announce::Auto: play_steps(kCueAuto, sizeof(kCueAuto) / sizeof(kCueAuto[0]), before); break;
      case chaka::Announce::Stop: play_steps(kCueStop, sizeof(kCueStop) / sizeof(kCueStop[0]), before); break;
      case chaka::Announce::Driver: play_steps(kCueDriver, sizeof(kCueDriver) / sizeof(kCueDriver[0]), before); break;
      case chaka::Announce::TakeOver:
        if (alarm == chaka::Alarm::Harder || alarm == chaka::Alarm::Insist) play_steps(kCueHarder, sizeof(kCueHarder) / sizeof(kCueHarder[0]), before);
        else play_steps(kCueTakeOver, sizeof(kCueTakeOver) / sizeof(kCueTakeOver[0]), before);
        break;
      case chaka::Announce::Lost: play_steps(kCueLost, sizeof(kCueLost) / sizeof(kCueLost[0]), before); break;
      default: play_steps(kCueUnsure, sizeof(kCueUnsure) / sizeof(kCueUnsure[0]), before); break;
    }
  }
  close_i2s();
  Serial.printf("sound %s %s ms %u gap %.1f\n", r.voice ? "voice" : "tone", chaka::announce_name(r.state),
                (unsigned)((esp_timer_get_time() - start) / 1000), worst_gap_us / 1000.0f);
}

volatile bool voice_pending = false;  // a phrase is queued or playing: more presses do not stack up

void task(void*) {
  Request r;
  chaka::AlarmBeat beat;
  for (;;) {
    if (xQueueReceive(queue, &r, pdMS_TO_TICKS(kAlarmPollMs)) != pdTRUE) {
      if (!beat.due(wanted(), millis())) continue;
      r = Request{false, chaka::Announce::TakeOver};
    }
    busy_ = true;
    for (int ms = 0; ms < kFrameWaitMs && screen_task::sending(); ++ms) vTaskDelay(pdMS_TO_TICKS(1));
    play(r);
    if (r.voice) voice_pending = false;
    if (uxQueueMessagesWaiting(queue) == 0) busy_ = false;
  }
}

void post(bool voice, chaka::Announce a) {
  if (!queue) return;
  if (voice && voice_pending) return;
  const Request r{voice, a};
  if (xQueueSend(queue, &r, 0) != pdTRUE) {
    Serial.println("speaker: busy, dropped");
    return;
  }
  if (voice) voice_pending = true;
}

}  // namespace

void pins_low() {
  for (int pin : {pins::AMP_BCLK, pins::AMP_LRC, pins::AMP_DIN}) {
    pinMode(pin, OUTPUT);
    digitalWrite(pin, LOW);
  }
}

bool begin() {
  pins_low();
  queue = xQueueCreate(3, sizeof(Request));
  if (!queue) return false;
  // Core 0, above the screen task: the Arduino loop (CAN, UDP, serial) stays alone on core 1.
  return xTaskCreatePinnedToCore(task, "speaker", 4096, nullptr, 2, nullptr, 0) == pdPASS;
}

void tone(chaka::Announce a, bool even_muted) {
  if (even_muted || !muted_) post(false, a);
}

void say(chaka::Announce a) { post(true, a); }

void set_muted(bool on) {
  muted_ = on;
  // Drop what is still queued. A queued phrase goes too, so voice_pending must not stay stuck.
  if (on && queue) {
    xQueueReset(queue);
    voice_pending = false;
  }
}

void set_tail(int ms) { tail_ms_ = ms; }

bool muted() { return muted_; }
bool busy() { return busy_; }

}  // namespace speaker
