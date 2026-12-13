// esp_idf.h: the few calls of ESP-IDF, FreeRTOS and the panel that the speaker and the screen of the box use, for test_box.
// Each task is a thread, but one runs at a time and only while the clock of the test stands still. The Makefile gives this
// file every name that the firmware includes (freertos/task.h, driver/i2s.h...). Only what they need: a new call goes here.
#pragma once

#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <deque>
#include <vector>

extern int64_t clock_us;
void block_us(int64_t us);          // the task that calls it stops for that long
int start_task(void (*f)(void*));
int this_task();
void wake_task(int task);

using esp_err_t = int;
constexpr int ESP_OK = 0;
#define DMA_ATTR alignas(4)
inline int64_t esp_timer_get_time() { return clock_us; }
inline const char* esp_err_to_name(int) { return "error"; }
constexpr int MALLOC_CAP_INTERNAL = 1, MALLOC_CAP_32BIT = 2, MALLOC_CAP_8BIT = 4;
inline void* heap_caps_malloc(size_t n, int) { return malloc(n); }

constexpr uint32_t portMAX_DELAY = 0xFFFFFFFFu;
constexpr int pdPASS = 1, pdTRUE = 1;
constexpr uint32_t pdMS_TO_TICKS(uint32_t ms) { return ms; }
inline void vTaskDelay(uint32_t ms) { block_us(ms * 1000LL); }
inline int xTaskCreatePinnedToCore(void (*f)(void*), const char*, int, void*, int, void*, int) { return start_task(f); }

using SemaphoreHandle_t = bool*;  // true: taken. No task stops while it holds one, so nobody ever waits for it
inline SemaphoreHandle_t xSemaphoreCreateMutex() { return new bool(false); }
inline void xSemaphoreTake(SemaphoreHandle_t s, uint32_t) { assert(!*s), *s = true; }
inline void xSemaphoreGive(SemaphoreHandle_t s) { *s = false; }

struct HostQueue {
  size_t length, size;
  std::deque<std::vector<uint8_t>> items;
  int waits = 0;  // the task that waits for one
};
using QueueHandle_t = HostQueue*;
inline QueueHandle_t xQueueCreate(size_t length, size_t size) { return new HostQueue{length, size, {}}; }
inline int xQueueSend(QueueHandle_t q, const void* item, uint32_t) {
  if (q->items.size() >= q->length) return 0;
  const uint8_t* p = static_cast<const uint8_t*>(item);
  q->items.emplace_back(p, p + q->size);
  if (q->waits) wake_task(q->waits);
  return pdTRUE;
}
inline int xQueueReceive(QueueHandle_t q, void* out, uint32_t ms) {
  if (q->items.empty()) q->waits = this_task(), block_us(ms * 1000LL), q->waits = 0;
  if (q->items.empty()) return 0;
  memcpy(out, q->items.front().data(), q->size);
  q->items.pop_front();
  return pdTRUE;
}
inline void xQueueReset(QueueHandle_t q) { q->items.clear(); }

// The clips partition. Empty: there is none.
constexpr int ESP_PARTITION_TYPE_DATA = 1, ESP_PARTITION_SUBTYPE_ANY = 255, SPI_FLASH_MMAP_DATA = 0;
using spi_flash_mmap_handle_t = uint32_t;
struct esp_partition_t {
  uint32_t size;
};
extern std::vector<uint8_t> clips_partition;
inline const esp_partition_t* esp_partition_find_first(int, int, const char*) {
  static esp_partition_t p;
  p.size = static_cast<uint32_t>(clips_partition.size());
  return p.size ? &p : nullptr;
}
inline int esp_partition_read(const esp_partition_t*, size_t at, void* out, size_t n) { return memcpy(out, clips_partition.data() + at, n), ESP_OK; }
inline int esp_partition_mmap(const esp_partition_t*, size_t, size_t, int, const void** out, uint32_t*) { return *out = clips_partition.data(), ESP_OK; }
inline void spi_flash_munmap(uint32_t) {}

// The speaker takes as long as the real one: a write waits while its ring is full.
using i2s_port_t = int;
using i2s_mode_t = int;
constexpr int I2S_NUM_1 = 1, I2S_MODE_MASTER = 1, I2S_MODE_TX = 4, I2S_BITS_PER_SAMPLE_16BIT = 16, I2S_CHANNEL_FMT_RIGHT_LEFT = 0,
              I2S_COMM_FORMAT_STAND_I2S = 1, I2S_PIN_NO_CHANGE = -1;
struct i2s_config_t {
  int mode;
  uint32_t sample_rate;
  int bits_per_sample, channel_format, communication_format, dma_buf_count, dma_buf_len;
  bool tx_desc_auto_clear;
};
struct i2s_pin_config_t {
  int mck_io_num, bck_io_num, ws_io_num, data_out_num, data_in_num;
};
inline int64_t i2s_rate = 1, i2s_ring_us = 0, i2s_empty_us = 0;  // i2s_empty_us: when the last sample leaves
inline int i2s_driver_install(int, const i2s_config_t* c, int, void*) {
  i2s_rate = c->sample_rate, i2s_ring_us = c->dma_buf_count * c->dma_buf_len * 1000000LL / i2s_rate, i2s_empty_us = clock_us;
  return ESP_OK;
}
inline int i2s_set_pin(int, const i2s_pin_config_t*) { return ESP_OK; }
inline int i2s_driver_uninstall(int) { return ESP_OK; }
inline int i2s_write(int, const void*, size_t bytes, size_t* written, uint32_t) {
  if (i2s_empty_us < clock_us) i2s_empty_us = clock_us;
  i2s_empty_us += static_cast<int64_t>(bytes / 4) * 1000000 / i2s_rate;
  *written = bytes;
  if (i2s_empty_us - clock_us > i2s_ring_us) block_us(i2s_empty_us - clock_us - i2s_ring_us);
  return ESP_OK;
}

namespace lgfx {
struct swap565_t {
  uint16_t raw;
};
}  // namespace lgfx
extern uint16_t panel[240][320];  // what the screen shows
struct PanelLGFX {
  int at = 0;
  void init() {}
  void setRotation(int) {}
  void fillScreen(int) {}
  void invertDisplay(bool) {}
  void set_spi_hz(uint32_t) {}
  void set_drive(int) {}
  void startWrite() {}
  void endWrite() {}
  void waitDMA() {}
  void setAddrWindow(int, int, int, int) { at = 0; }
  void writePixelsDMA(const lgfx::swap565_t* px, int32_t n) {
    assert(at + n <= 320 * 240);
    memcpy(&panel[0][0] + at, px, static_cast<size_t>(n) * 2);
    at += n;
  }
};
