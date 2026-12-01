// Runtime behind ESP_I2S.h for the Android build. See the note there.
#include "ESP_I2S.h"
#include <SDL.h>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <mutex>
#include <atomic>
#include <thread>
#include <vector>

// The last sound effect the game queued, for main_android.cpp's vibrator (-2: none).
std::atomic<int> g_hapticSfx{-2};

namespace {

struct Queue {
  std::mutex mutex;
  std::condition_variable ready;
  std::deque<std::vector<uint8_t>> items;
  size_t itemSize = 0, capacity = 0;
};

SDL_AudioDeviceID gDevice = 0;
int gRate = 16000;

}  // namespace

QueueHandle_t xQueueCreate(size_t count, size_t itemSize) {
  auto *q = new Queue();
  q->capacity = count;
  q->itemSize = itemSize;
  return q;
}

int xQueueSend(QueueHandle_t handle, const void *item, uint32_t) {
  auto *q = static_cast<Queue *>(handle);
  // audio.cpp's queue item starts {uint8_t kind, uint8_t sfx}; kind 0 is a sound
  // effect (a cry is kind 1). Effects are what the game punctuates with, so they
  // are what vibrates.
  const auto *head = static_cast<const uint8_t *>(item);
  if (q->itemSize >= 2 && head[0] == 0) g_hapticSfx.store(head[1]);
  std::lock_guard<std::mutex> lock(q->mutex);
  if (q->items.size() >= q->capacity) return pdFALSE;   // full: dropped, as on the board
  const auto *bytes = static_cast<const uint8_t *>(item);
  q->items.emplace_back(bytes, bytes + q->itemSize);
  q->ready.notify_one();
  return pdTRUE;
}

int xQueueReceive(QueueHandle_t handle, void *item, uint32_t waitMs) {
  auto *q = static_cast<Queue *>(handle);
  std::unique_lock<std::mutex> lock(q->mutex);
  if (q->items.empty() && waitMs)
    q->ready.wait_for(lock, std::chrono::milliseconds(waitMs), [&] { return !q->items.empty(); });
  if (q->items.empty()) return pdFALSE;
  memcpy(item, q->items.front().data(), q->itemSize);
  q->items.pop_front();
  return pdTRUE;
}

int xTaskCreatePinnedToCore(TaskFunction_t task, const char *, uint32_t, void *arg,
                            uint32_t, void *, int) {
  std::thread(task, arg).detach();   // the audio task never returns
  return pdTRUE;
}

bool androidAudioBegin(int sampleRate) {
  if (gDevice) return true;
  if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) return false;
  SDL_AudioSpec want{}, have{};
  want.freq = sampleRate;
  want.format = AUDIO_S16SYS;
  want.channels = 2;
  want.samples = 512;
  want.callback = nullptr;   // queued audio: the task pushes, SDL drains
  gDevice = SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0);
  if (!gDevice) return false;
  gRate = sampleRate;
  SDL_PauseAudioDevice(gDevice, 0);
  return true;
}

// Blocks while more than ~80 ms is already waiting, the way a full DMA ring
// blocks i2s.write() on the board. That back-pressure is the audio task's only
// clock: music tempo and effect lengths are counted in samples written.
size_t androidAudioWrite(const uint8_t *data, size_t length) {
  if (!gDevice || !length) return length;
  const Uint32 limit = (Uint32)(gRate * 4 * 80 / 1000);
  while (SDL_GetQueuedAudioSize(gDevice) > limit) SDL_Delay(5);
  SDL_QueueAudio(gDevice, data, (Uint32)length);
  return length;
}
