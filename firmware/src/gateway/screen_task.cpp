// screen_task.cpp: mailbox, clip partition and frame loop of the box screen. One strip is decoded while the previous
// one leaves over DMA; a frame that comes late is skipped, so the clips keep their speed.
#include "screen_task.h"

#include <Arduino.h>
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

constexpr uint32_t kDrawnPollMs = 10;
constexpr uint32_t kHoldPollMs = 5;

// What loop() asked for and the task has not taken yet. -1: nothing.
struct Mail {
  bool fresh = false;
  ScreenModel model;
  int rotation = -1, invert = -1, swap_rb = -1, spi_mhz = -1, drive = -1, hold = -1, links = -1;
  bool intro = false;
};

SemaphoreHandle_t lock = nullptr;
Mail mail;
Stats stats;

PanelLGFX lcd;
Screen drawn(lcd);
chaka::ClipPack pack;
FrameMemory mem = {};
std::atomic<bool> sending_{false};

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

// Maps the clips and reserves the memory to play them. On failure the reason goes to the serial port.
bool open_clips() {
  const esp_partition_t* part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "clips");
  if (!part) {
    Serial.println("screen: drawn, no clips partition");
    return false;
  }
  // The total size sits at byte 16 of the header: only what the pack uses is mapped, not the 12 MB.
  uint32_t size = 0;
  if (esp_partition_read(part, 16, &size, sizeof(size)) != ESP_OK || size < chaka::kPackHeaderLen || size > part->size) {
    Serial.println("screen: drawn, clips partition empty");
    return false;
  }
  const void* data = nullptr;
  spi_flash_mmap_handle_t handle;
  const esp_err_t err = esp_partition_mmap(part, 0, size, SPI_FLASH_MMAP_DATA, &data, &handle);
  if (err != ESP_OK) {
    Serial.printf("screen: drawn, clips not mapped (%s)\n", esp_err_to_name(err));
    return false;
  }
  const chaka::PackError e = pack.open(static_cast<const uint8_t*>(data), size);
  if (e != chaka::PackError::None || pack.width() != pins::TFT_WIDTH || pack.height() != pins::TFT_HEIGHT) {
    Serial.printf("screen: drawn, clips refused (%s, %ux%u)\n", chaka::pack_error_name(e), pack.width(), pack.height());
    spi_flash_munmap(handle);
    return false;
  }
  for (uint16_t*& s : mem.strip) {
    s = static_cast<uint16_t*>(heap_caps_malloc(pins::TFT_WIDTH * kStripLines * sizeof(uint16_t), MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
  }
  mem.pool = static_cast<uint8_t*>(heap_caps_malloc(kJpegPoolLen, MALLOC_CAP_INTERNAL | MALLOC_CAP_32BIT | MALLOC_CAP_8BIT));
  if (!mem.strip[0] || !mem.strip[1] || !mem.pool) {
    Serial.println("screen: drawn, no memory for the clips");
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
}

void play_frame(const chaka::Shot& shot, bool swap_rb) {
  uint32_t send_us = 0;
  const int64_t t0 = esp_timer_get_time();
  sending_ = true;
  lcd.startWrite();
  lcd.setAddrWindow(0, 0, pack.width(), pack.height());
  const int err = paint_frame(pack, shot, swap_rb, mem, send_strip, &send_us);
  const int64_t t1 = esp_timer_get_time();
  lcd.waitDMA();
  lcd.endWrite();
  sending_ = false;
  const int64_t t2 = esp_timer_get_time();
  note(true, static_cast<uint32_t>(t2 - t0), send_us + static_cast<uint32_t>(t2 - t1), err != 0);
}

chaka::ClipInput input_of(const ScreenModel& m, bool qnx_ever) {
  chaka::ClipInput in;
  in.can_up = m.car_alive && m.bus == chaka::BusState::Running;
  in.wifi_up = m.wifi_up;
  in.qnx_up = m.qnx_alive;
  chaka::read_decision(m.qnx_alive, m.decision_fresh, m.who_drives, in);
  if (!qnx_ever) chaka::name_wait(in);
  return in;
}

void task(void*) {
  drawn.begin();
  const bool have_clips = open_clips();
  if (!have_clips) drawn.boot_animation();

  chaka::ClipPlayer player(pack);
  chaka::FramePacer pacer(pack.fps());
  chaka::Shot shot, shown;
  bool on_clips = false, started = false, redraw = true;
  bool swap_rb = pins::DISPLAY_SWAP_RB;
  bool hold = true;
  bool qnx_ever = false;  // heard since power-on
  int clip_rotation = pins::CLIP_ROTATION;

  for (;;) {
    const Mail in = take_mail();
    qnx_ever |= in.model.qnx_alive || in.links > 0;

    const bool clips = have_clips && in.model.takeover;
    if (clips != on_clips || !started) {
      if (clips) {
        lcd.setRotation(clip_rotation);
        if (started) player.skip_intro();
        pacer.restart(esp_timer_get_time());
      } else {
        drawn.resume();
      }
      on_clips = clips;
      started = redraw = true;
    }

    if (in.rotation >= 0) {
      const int r = in.rotation & 7;
      if (!clips) {
        drawn.set_rotation(r);
        Serial.printf("rotation %d (drawn screen)\n", r);
      } else if (r % 2 == 0) {
        clip_rotation = r;
        lcd.setRotation(r);
        Serial.printf("rotation %d (clips)\n", r);
      } else {
        Serial.println("rotation: the clips are landscape, use 0, 2, 4 or 6");
      }
    }
    if (in.invert >= 0) {
      lcd.invertDisplay(in.invert != 0);
      Serial.printf("invert %d\n", in.invert);
    }
    if (in.swap_rb >= 0) {
      swap_rb = in.swap_rb != 0;
      drawn.set_swap_rb(swap_rb);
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
    if (in.links >= 0) drawn.set_links_seen(in.links != 0);
    if (in.intro) {
      if (clips) player.restart();
      Serial.println(clips ? "intro" : "intro: the clips are not on screen");
    }
    redraw |= in.rotation >= 0 || in.invert >= 0 || in.swap_rb >= 0 || in.spi_mhz > 0;

    if (!clips) {
      if (in.fresh) {
        const int64_t t = esp_timer_get_time();
        drawn.draw(in.model);
        note(false, static_cast<uint32_t>(esp_timer_get_time() - t), 0, false);
      }
      vTaskDelay(pdMS_TO_TICKS(kDrawnPollMs));
      continue;
    }

    if (hold && speaker::busy()) {
      pacer.restart(esp_timer_get_time());  // the clip goes on from here, it does not jump
      if (chaka::may_wait(shown, input_of(in.model, qnx_ever))) {
        vTaskDelay(pdMS_TO_TICKS(kHoldPollMs));
        continue;
      }
    }
    const uint32_t due = pacer.due(esp_timer_get_time());
    if (due > 1) {
      Guard g;
      stats.skipped += due - 1;
    }
    for (uint32_t i = 0; i < due; ++i) shot = player.next(input_of(in.model, qnx_ever));
    if (due > 0 && (redraw || !(shot == shown))) {
      play_frame(shot, swap_rb);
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
  mail.fresh = true;
}

void set_rotation(int r) { Guard g; mail.rotation = r & 7; }
void set_invert(bool on) { Guard g; mail.invert = on; }
void set_swap_rb(bool on) { Guard g; mail.swap_rb = on; }
void set_spi_mhz(int mhz) { Guard g; mail.spi_mhz = mhz; }
void set_drive(int level) { Guard g; mail.drive = level & 3; }
void set_hold(bool on) { Guard g; mail.hold = on; }
void replay_intro() { Guard g; mail.intro = true; }
void set_links_seen(bool seen) { Guard g; mail.links = seen; }

bool sending() { return sending_; }

Stats take_stats() {
  Guard g;
  const Stats s = stats;
  stats = Stats{};
  stats.clips = s.clips;
  return s;
}

}  // namespace screen_task
