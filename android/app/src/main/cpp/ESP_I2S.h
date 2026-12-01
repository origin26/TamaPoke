// The board's I2S + FreeRTOS, as the Android app supplies them to the REAL
// audio.cpp: the audio task is a std::thread, its effect queue a mutex-guarded
// deque, and the I2S DMA write a blocking push into SDL's audio queue -- which
// is what paces the task exactly the way the codec's DMA does on the board.
#pragma once
#include "Arduino.h"

using QueueHandle_t = void *;
using TaskFunction_t = void (*)(void *);
constexpr int pdTRUE = 1;
constexpr int pdFALSE = 0;
constexpr int HIGH = 1;
constexpr int LOW = 0;
constexpr int I2S_MODE_STD = 0;
constexpr int I2S_DATA_BIT_WIDTH_16BIT = 16;
constexpr int I2S_SLOT_MODE_STEREO = 2;
constexpr int I2S_STD_SLOT_BOTH = 3;

inline uint32_t pdMS_TO_TICKS(uint32_t ms) { return ms; }
inline void digitalWrite(int, int) {}   // the amplifier enable pin: nothing to switch

QueueHandle_t xQueueCreate(size_t count, size_t itemSize);
int xQueueSend(QueueHandle_t queue, const void *item, uint32_t waitMs);
int xQueueReceive(QueueHandle_t queue, void *item, uint32_t waitMs);
int xTaskCreatePinnedToCore(TaskFunction_t task, const char *name, uint32_t stack,
                            void *arg, uint32_t priority, void *handle, int core);
bool androidAudioBegin(int sampleRate);
size_t androidAudioWrite(const uint8_t *data, size_t length);

class I2SClass {
public:
  void setPins(int, int, int, int, int) {}
  bool begin(int, int rate, int, int, int) { return androidAudioBegin(rate); }
  size_t write(uint8_t *data, size_t length) { return androidAudioWrite(data, length); }
};
