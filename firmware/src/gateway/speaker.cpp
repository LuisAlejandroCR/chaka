// speaker.cpp: tones and spoken phrases on the MAX98357A through the legacy I2S driver of Arduino-ESP32 2.0.x.
// One request at a time from a small queue; each opens I2S, writes the sound plus a tail of silence (the DMA ring
// would otherwise cut the end into a click), then uninstalls the driver and drives the pins low again. Between two sounds
// the picture always gets the time of one frame.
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

static_assert(sizeof(kVoiceClips) / sizeof(kVoiceClips[0]) == chaka::kPhraseCount - 1, "one clip per phrase");

constexpr i2s_port_t kPort = I2S_NUM_1;
constexpr uint32_t kRate = kVoiceRate;  // tones use the same rate as the clips
constexpr int16_t kToneAmp = 6000, kSoftAmp = 3600;
constexpr size_t kBlock = 256;  // frames per write
constexpr int kFrameWaitMs = 150;  // a frame of the screen takes up to 70 ms
constexpr uint32_t kPaintMs = 60;  // enough to start a frame: the number of the countdown changes between two sounds

// The DMA ring, in frames. A sound leaves one ring after it is written, and the picture waits for that too. The soft ones are
// short and come while the picture moves, so theirs is small: 16 ms, which the amplifier needs anyway to wake up.
struct Ring {
  int count, len;
};
constexpr Ring kRing = {6, 256}, kSoftRing = {4, 64};

constexpr uint32_t kAlarmPollMs = 20;

struct Request {
  chaka::Sound sound;
  chaka::Phrase phrase;    // instead of the sound
  chaka::Announce state;   // the one that it names
  bool always;             // it names none, or it is a test: no state cuts it
  chaka::Alarm alarm;      // the one of the moment when it was asked for
};

QueueHandle_t queue = nullptr;
volatile bool muted_ = false;
std::atomic<bool> busy_{false}, talks_{false};  // written by the task alone
volatile int volume_ = 100;
uint32_t ended_ms = 0;
volatile int tail_ms_ = 128;  // silence after a sound that is not soft; under 96 the DMA ring would cut its end
int64_t last_write_us = 0;
uint32_t worst_gap_us = 0;  // between two writes: over 96 ms the DMA ran dry and the sound broke
int16_t buf[kBlock * 2];  // stereo frames, only touched by the task

bool open_i2s(const Ring& ring) {
  i2s_config_t cfg = {};
  cfg.mode = static_cast<i2s_mode_t>(I2S_MODE_MASTER | I2S_MODE_TX);
  cfg.sample_rate = kRate;
  cfg.bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT;
  cfg.channel_format = I2S_CHANNEL_FMT_RIGHT_LEFT;
  cfg.communication_format = I2S_COMM_FORMAT_STAND_I2S;
  cfg.dma_buf_count = ring.count;
  cfg.dma_buf_len = ring.len;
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

// What a sound belongs to. It is old, and cut short, once that is over.
struct Cause {
  chaka::Alarm alarm;             // the one it was asked in: every sound is old when an alarm starts or ends
  bool follows = false;           // a phrase of that alarm
  const Request* asked = nullptr; // a tone or a phrase that names a state
  bool over() const {
    const chaka::Alarm now = wanted();
    if ((alarm == chaka::Alarm::Quiet) != (now == chaka::Alarm::Quiet)) return true;
    const chaka::Phrase says = chaka::phrase_after(now, 0);  // an alarm that says nothing lets the one before it finish
    if (follows && says != chaka::Phrase::None && says != chaka::phrase_after(alarm, 0)) return true;
    return asked && !asked->always && asked->state != state;
  }
};

void write_frames(size_t frames) {
  size_t written = 0;
  i2s_write(kPort, buf, frames * 2 * sizeof(int16_t), &written, portMAX_DELAY);
  const int64_t now = esp_timer_get_time();
  if (last_write_us != 0 && now - last_write_us > worst_gap_us) worst_gap_us = static_cast<uint32_t>(now - last_write_us);
  last_write_us = now;
}

void close_i2s(int silence) {
  memset(buf, 0, sizeof(buf));
  // The silence pushes the last sound out of the DMA.
  for (int left = silence; left > 0; left -= static_cast<int>(kBlock)) write_frames(kBlock);
  i2s_driver_uninstall(kPort);
  pins_low();
}

// The picture stops, at the end of the frame that is on its way.
void take_screen() {
  const uint32_t rested = millis() - ended_ms;
  if (rested < kPaintMs) vTaskDelay(pdMS_TO_TICKS(kPaintMs - rested));
  busy_ = true;
  for (int ms = 0; ms < kFrameWaitMs && screen_task::sending(); ++ms) vTaskDelay(pdMS_TO_TICKS(1));
}

void give_screen() {
  busy_ = false;
  ended_ms = millis();
}

void write_note(const chaka::Note& n, bool soft, const Cause& why, bool& cut) {
  const uint32_t fade = kRate / 200;  // of a note that is cut: 5 ms
  const float amp = (soft ? kSoftAmp : kToneAmp) * volume_ / 100.0f;
  const float step = 2.0f * static_cast<float>(M_PI) * n.hz / kRate;
  const uint32_t total = kRate * n.ms / 1000;
  uint32_t stop = total;
  float phase = 0;
  for (uint32_t done = 0; done < stop;) {
    if (!cut && why.over()) {  // down its ramp, and nothing after it
      cut = true;
      if (done == 0) return;
      if (total - done > fade) stop = done + fade;
    }
    size_t f = 0;
    for (; f < kBlock && done < stop; ++f, ++done) {
      float level = n.hz == 0 ? 0 : chaka::note_level(soft, done, total, kRate);
      if (stop < total) level *= static_cast<float>(stop - done) / fade;
      buf[f * 2] = buf[f * 2 + 1] = static_cast<int16_t>(sinf(phase) * amp * level);
      phase += step;
    }
    write_frames(f);
  }
}

// A phrase that is cut fades in one block, 16 ms.
void write_clip(const VoiceClip& c, const Cause& why, bool& cut) {
  for (size_t done = 0; done < c.samples && !cut;) {
    cut = why.over();
    size_t f = 0;
    for (; f < kBlock && done < c.samples; ++f, ++done) {
      const int fade = cut ? static_cast<int>(kBlock - f) : static_cast<int>(kBlock);
      buf[f * 2] = buf[f * 2 + 1] = static_cast<int16_t>(c.pcm[done] * volume_ / 100 * fade / static_cast<int>(kBlock));
    }
    write_frames(f);
  }
}

// One sound, from a quiet speaker to a quiet speaker. A long silence inside it gives the picture back meanwhile.
void sound(chaka::Sound s, chaka::Phrase p, const Cause& why) {
  const chaka::Tune t = chaka::tune_of(s);
  const bool voice = p != chaka::Phrase::None;
  const Ring& ring = !voice && t.soft ? kSoftRing : kRing;
  const int silence = !voice && t.soft ? ring.count * ring.len : static_cast<int>(kRate) * tail_ms_ / 1000;
  bool cut = false;
  last_write_us = 0;
  worst_gap_us = 0;
  take_screen();
  const int64_t start = esp_timer_get_time();
  bool open = open_i2s(ring);
  if (open && voice) write_clip(kVoiceClips[static_cast<uint8_t>(p) - 1], why, cut);
  for (uint8_t k = 0; open && !voice && k < t.count && !cut; ++k) {
    if (t.notes[k].hz != 0 || t.notes[k].ms < chaka::kPaintGapMs) {
      write_note(t.notes[k], t.soft, why, cut);
      continue;
    }
    close_i2s(silence);
    give_screen();
    vTaskDelay(pdMS_TO_TICKS(t.notes[k].ms));
    take_screen();
    last_write_us = 0;
    open = open_i2s(ring);
  }
  if (open) close_i2s(silence);
  else pins_low();
  give_screen();
  if (!open) Serial.println("speaker: i2s FAILED");
  Serial.printf("sound %s ms %u gap %.1f%s\n", voice ? chaka::phrase_name(p) : chaka::sound_name(s),
                (unsigned)((esp_timer_get_time() - start) / 1000), worst_gap_us / 1000.0f, cut ? " cut" : "");
}

volatile bool voice_pending = false;  // a phrase is queued or playing: more presses do not stack up

void task(void*) {
  Request r;
  chaka::AlarmBeat beat;
  for (;;) {
    if (xQueueReceive(queue, &r, pdMS_TO_TICKS(kAlarmPollMs)) == pdTRUE) {
      const Cause why{r.alarm, false, &r};
      if (!why.over()) sound(r.sound, r.phrase, why);  // it may have waited for the sound before it
      if (r.phrase != chaka::Phrase::None) voice_pending = false;
      continue;
    }
    const chaka::Alarm a = wanted();
    if (!beat.due(a, millis())) continue;
    talks_ = false;
    const bool first = beat.first();
    if (first && chaka::phrase_after(a, 0) != chaka::Phrase::None) talks_ = true;
    sound(chaka::sound_of(a), chaka::Phrase::None, Cause{a});
    const Cause why{a, true};
    for (uint8_t i = 0; first && chaka::phrase_after(a, i) != chaka::Phrase::None && !why.over(); ++i) sound(chaka::Sound::None, chaka::phrase_after(a, i), why);
  }
}

void post(const Request& r) {
  if (!queue) return;
  const bool voice = r.phrase != chaka::Phrase::None;
  if (voice && voice_pending) return;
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
  if (even_muted || !muted_) post(Request{chaka::sound_of(a), chaka::Phrase::None, a, even_muted, wanted()});
}

void play(chaka::Sound s, bool even_muted) {
  if (even_muted || !muted_) post(Request{s, chaka::Phrase::None, state, true, wanted()});
}

void say(chaka::Announce a) { post(Request{chaka::Sound::None, chaka::phrase_of(a), a, false, wanted()}); }

void speak(chaka::Phrase p) { post(Request{chaka::Sound::None, p, state, true, wanted()}); }

void set_muted(bool on) {
  muted_ = on;
  // Drop what is still queued. A queued phrase goes too, so voice_pending must not stay stuck.
  if (on && queue) {
    xQueueReset(queue);
    voice_pending = false;
  }
}

void set_tail(int ms) { tail_ms_ = ms; }
void set_volume(int percent) { volume_ = percent; }

bool muted() { return muted_; }
bool busy() { return busy_; }
bool talks() { return talks_; }

}  // namespace speaker
