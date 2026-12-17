#pragma once
// Single-threaded I2S source for src/mic.cpp. The runner supplies one
// complete, left-aligned sample block before each call to captureAudio().
#include <cstdint>
#include <cstring>
extern const int32_t* inputBlock;
using QueueHandle_t = void*;
using esp_err_t = int;
using i2s_mode_t = int;
enum { ESP_OK, I2S_NUM_0, I2S_MODE_MASTER, I2S_MODE_RX, I2S_BITS_PER_SAMPLE_32BIT,
       I2S_CHANNEL_FMT_ONLY_RIGHT, I2S_COMM_FORMAT_STAND_I2S, ESP_INTR_FLAG_LEVEL1,
       I2S_PIN_NO_CHANGE, I2S_CHANNEL_MONO, I2S_EVENT_RX_Q_OVF, I2S_EVENT_DMA_ERROR };
struct i2s_event_t { int type; };
struct i2s_config_t {
  int mode, sample_rate, bits_per_sample, channel_format, communication_format,
      intr_alloc_flags, dma_buf_count, dma_buf_len;
};
struct i2s_pin_config_t { int mck_io_num, bck_io_num, ws_io_num, data_out_num, data_in_num; };
inline int i2s_driver_install(int, const i2s_config_t*, int, QueueHandle_t*) { return ESP_OK; }
inline int i2s_set_pin(int, const i2s_pin_config_t*) { return ESP_OK; }
inline int i2s_set_clk(int, int, int, int) { return ESP_OK; }
inline int i2s_read(int, void* dst, size_t size, size_t* bytes, int) {
  memcpy(dst, inputBlock, size);
  *bytes = size;
  return ESP_OK;
}
constexpr bool pdTRUE = true;
inline bool xQueueReceive(QueueHandle_t, i2s_event_t*, int) { return false; }
inline int pdMS_TO_TICKS(int n) { return n; }
inline void vTaskDelay(int) {}
inline const char* esp_err_to_name(int) { return ""; }
inline struct SilentSerial { void printf(const char*, ...) {} } Serial;
