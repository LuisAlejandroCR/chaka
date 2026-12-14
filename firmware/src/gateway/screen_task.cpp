// screen_task.cpp: mailbox, clip partition and frame loop of the box screen. One strip is decoded while the previous
// one leaves over DMA; a frame that comes late is skipped, so the clips keep their speed.
#include "screen_task.h"

#include <Arduino.h>
#include <esp_attr.h>
#include <esp_heap_caps.h>
#include <esp_partition.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include <atomic>

#include "clip_frame.h"
#include "clip_pack.h"
#include "clip_player.h"
#include "lgfx_panel.h"
#include "pins.h"
#include "speaker.h"
#include "strip.h"

namespace screen_task {
namespace {

constexpr uint8_t kWordsFps = 24;  // how often the words alone are looked at: as with the clips
constexpr uint32_t kHoldPollMs = 2;
constexpr int64_t kShortHoldUs = 150000;  // after a sound shorter than this the clip keeps its time: two or three frames less

// What loop() asked for and the task has not taken yet. -1: nothing.
struct Mail {
  ScreenModel model;
  int rotation = -1, invert = -1, swap_rb = -1, spi_mhz = -1, drive = -1, hold = -1;
  bool intro = false;
};

SemaphoreHandle_t lock = nullptr;
Mail mail;
Stats stats;

PanelLGFX lcd;
chaka::ClipPack pack;
DMA_ATTR uint16_t strips[2][kFrameW * kStripLines];  // not from the heap: the words need them even when memory is short
FrameMemory mem = {{strips[0], strips[1]}, nullptr};
std::atomic<bool> sending_{false};
std::atomic<int> intro_frame_{0};

struct Guard {
  Guard() { xSemaphoreTake(lock, portMAX_DELAY); }
  ~Guard() { xSemaphoreGive(lock); }
};

Mail take_mail() {
  Guard g;
  const Mail m = mail;
  const ScreenModel last = mail.model;
  mail = Mail{};
  mail.model = last;
  return m;
}

// Maps the clips and reserves the memory to decode them. On failure the reason goes to the serial port.
bool open_clips() {
  const esp_partition_t* part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "clips");
  if (!part) {
    Serial.println("screen: words, no clips partition");
    return false;
  }
  // The total size sits at byte 16 of the header: only what the pack uses is mapped, not the 12 MB.
  uint32_t size = 0;
  if (esp_partition_read(part, 16, &size, sizeof(size)) != ESP_OK || size < chaka::kPackHeaderLen || size > part->size) {
    Serial.println("screen: words, clips partition empty");
    return false;
  }
  const void* data = nullptr;
  spi_flash_mmap_handle_t handle;
  const esp_err_t err = esp_partition_mmap(part, 0, size, SPI_FLASH_MMAP_DATA, &data, &handle);
  if (err != ESP_OK) {
    Serial.printf("screen: words, clips not mapped (%s)\n", esp_err_to_name(err));
    return false;
  }
  const chaka::PackError e = pack.open(static_cast<const uint8_t*>(data), size);
  if (e != chaka::PackError::None || pack.width() != kFrameW || pack.height() != kFrameH) {
    Serial.printf("screen: words, clips refused (%s, %ux%u)\n", chaka::pack_error_name(e), pack.width(), pack.height());
    spi_flash_munmap(handle);
    return false;
  }
  mem.pool = static_cast<uint8_t*>(heap_caps_malloc(kJpegPoolLen, MALLOC_CAP_INTERNAL | MALLOC_CAP_32BIT | MALLOC_CAP_8BIT));
  if (!mem.pool) {
    Serial.println("screen: words, no memory for the clips");
    return false;
  }
  Serial.printf("screen: clips, %lu bytes, %u fps\n", (unsigned long)pack.size(), pack.fps());
  return true;
}

// Starting a transfer waits for the previous one, so the other strip is free when this returns.
void send_strip(void* ctx, const uint16_t* px, size_t count) {
  const int64_t t = esp_timer_get_time();
  lcd.writePixelsDMA(reinterpret_cast<const lgfx::swap565_t*>(px), static_cast<int32_t>(count));
  *static_cast<uint32_t*>(ctx) += static_cast<uint32_t>(esp_timer_get_time() - t);
}

void note(bool clips, uint32_t total_us, uint32_t send_us, bool failed) {
  Guard g;
  stats.clips = clips;
  ++stats.frames;
  stats.failed += failed;
  stats.decode_us += total_us - send_us;
  stats.send_us += send_us;
  if (total_us > stats.worst_us) stats.worst_us = total_us;
  static int64_t last_us = 0;
  const int64_t now_us = esp_timer_get_time();
  if (last_us != 0 && now_us - last_us > stats.gap_us) stats.gap_us = static_cast<uint32_t>(now_us - last_us);
  last_us = now_us;
}

// loop() gives each landing its note. It hears of the frame before it is sent, so the note starts as soon as it is there.
void tell_intro(int frame) {
  Guard g;
  if (!mail.intro) intro_frame_ = frame;  // else the animation is about to start again: see replay_intro()
}

// False when the frame could not be read: what is on the panel is then broken.
bool play_frame(const chaka::Shot& shot, bool clips, bool swap_rb) {
  uint32_t send_us = 0;
  const int64_t t0 = esp_timer_get_time();
  sending_ = true;
  lcd.startWrite();
  lcd.setAddrWindow(0, 0, kFrameW, kFrameH);
  const int err = paint_frame(pack, shot, swap_rb, mem, send_strip, &send_us);
  const int64_t t1 = esp_timer_get_time();
  lcd.waitDMA();
  lcd.endWrite();
  sending_ = false;
  const int64_t t2 = esp_timer_get_time();
  note(clips, static_cast<uint32_t>(t2 - t0), send_us + static_cast<uint32_t>(t2 - t1), err != 0);
  return err == 0;
}

chaka::ClipInput input_of(const ScreenModel& m) {
  chaka::ClipInput in;
  in.can_up = m.car_alive && m.bus == chaka::BusState::Running;
  in.wifi_up = m.wifi_up;
  in.qnx_up = m.qnx_alive;
  chaka::read_decision(m.qnx_alive, m.decision_fresh, m.who_drives, in);
  chaka::note_sensors(in, m.car_alive, m.car_flags);
  chaka::name_cause(in, m.decided_ever);
  in.ends_intro |= m.alarm;
  return in;
}

void task(void*) {
  lcd.init();
  lcd.setRotation(pins::CLIP_ROTATION);
  lcd.fillScreen(0);  // before the clips are opened: what the panel holds after its reset is white
  bool clips = open_clips();

  chaka::ClipPlayer player(pack);
  chaka::ClipHealth health;
  chaka::FramePacer pacer(clips ? pack.fps() : kWordsFps);
  chaka::Pulse pulse;
  chaka::Shot shot, shown;
  bool redraw = true;
  bool swap_rb = pins::DISPLAY_SWAP_RB;
  bool hold = true, held = false;
  int64_t held_us = 0;
  pacer.restart(esp_timer_get_time());

  for (;;) {
    const Mail in = take_mail();

    if (in.rotation >= 0) {
      if (in.rotation % 2 == 0) {
        lcd.setRotation(in.rotation);
        Serial.printf("rotation %d\n", in.rotation);
      } else {
        Serial.println("rotation: the screen is landscape, use 0, 2, 4 or 6");
      }
    }
    if (in.invert >= 0) {
      lcd.invertDisplay(in.invert != 0);
      Serial.printf("invert %d\n", in.invert);
    }
    if (in.swap_rb >= 0) {
      swap_rb = in.swap_rb != 0;
      Serial.printf("swap_rb %d\n", in.swap_rb);
    }
    if (in.spi_mhz > 0) {
      lcd.set_spi_hz(static_cast<uint32_t>(in.spi_mhz) * 1000000);
      Serial.printf("spi %d MHz\n", in.spi_mhz);
    }
    if (in.drive >= 0) {
      lcd.set_drive(in.drive);
      Serial.printf("drive %d\n", in.drive);
    }
    if (in.hold >= 0) {
      hold = in.hold != 0;
      Serial.printf("hold %d\n", in.hold);
    }
    if (in.intro) {
      if (clips) player.restart();
      Serial.println(clips ? "intro" : "intro: the clips are not on screen");
    }
    redraw |= in.rotation >= 0 || in.invert >= 0 || in.swap_rb >= 0 || in.spi_mhz > 0;

    chaka::ClipInput now = input_of(in.model);
    if (hold && speaker::busy()) {
      if (!held) held_us = esp_timer_get_time();
      held = true;
      if (chaka::may_wait(shown, now)) {
        vTaskDelay(pdMS_TO_TICKS(kHoldPollMs));
        continue;
      }
      pacer.restart(esp_timer_get_time());
    } else if (held) {
      held = false;
      const int64_t now_us = esp_timer_get_time();
      if (now_us - held_us > kShortHoldUs) pacer.restart(now_us);  // the clip goes on from here, it does not jump
      if (!speaker::talks()) pulse.restart();  // a phrase belongs to the tone before it: the strong half stays
    }
    const uint32_t due = pacer.due(esp_timer_get_time());
    if (due > 1) {
      Guard g;
      stats.skipped += due - 1;
    }
    for (uint32_t i = 0; i < due; ++i) {
      now.flash = pulse.next(now.raised, clips ? pack.fps() : kWordsFps);
      shot = clips ? player.next(now) : chaka::text_shot(now);
    }
    if (due > 0) tell_intro(clips && !shot.word ? shot.frame : -1);
    if (due > 0 && (redraw || !(shot == shown))) {
      const bool ok = play_frame(shot, clips, swap_rb);
      health.painted(shot, ok);
      if (!ok) {
        // The words over the broken frame. The next frame is tried again, unless the clips are past saving.
        clips = health.good();
        Serial.printf("screen: %s, frame %u of %s cannot be read\n", clips ? "clips" : "words", shot.frame, chaka::clip_name(shot.clip));
        shot = chaka::text_shot(now);
        play_frame(shot, false, swap_rb);
      }
      shown = shot;
      redraw = false;
    }
    // At least one tick, also when late: the idle task of this core feeds the watchdog.
    const uint32_t wait_ms = (pacer.wait_us(esp_timer_get_time()) + 999) / 1000;
    vTaskDelay(pdMS_TO_TICKS(wait_ms > 0 ? wait_ms : 1));
  }
}

}  // namespace

bool begin() {
  lock = xSemaphoreCreateMutex();
  if (!lock) return false;
  // Core 0, below the speaker: a sound is never cut by a frame.
  return xTaskCreatePinnedToCore(task, "screen", 8192, nullptr, 1, nullptr, 0) == pdPASS;
}

void show(const ScreenModel& m) {
  Guard g;
  mail.model = m;
}

void set_rotation(int r) { Guard g; mail.rotation = r & 7; }
void set_invert(bool on) { Guard g; mail.invert = on; }
void set_swap_rb(bool on) { Guard g; mail.swap_rb = on; }
void set_spi_mhz(int mhz) { Guard g; mail.spi_mhz = mhz; }
void set_drive(int level) { Guard g; mail.drive = level & 3; }
void set_hold(bool on) { Guard g; mail.hold = on; }
void replay_intro() { Guard g; mail.intro = true; intro_frame_ = 0; }

bool sending() { return sending_; }
int intro_frame() { return intro_frame_; }

Stats take_stats() {
  Guard g;
  const Stats s = stats;
  stats = Stats{};
  stats.clips = s.clips;
  return s;
}

}  // namespace screen_task
