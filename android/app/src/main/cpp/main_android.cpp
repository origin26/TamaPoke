// TamaPoke on an Android phone: the real firmware (TamaPoke.ino and its
// modules, unmodified), with the desktop emulator's hardware layer
// (tools/emu) and SDL drawing the 466x466 round panel full-width.
//
// What differs from tools/emu/main_sdl.cpp, and why:
//   - the panel is circular on screen: outside the circle is black, as on the
//     board, instead of the emulator's dimmed debug view;
//   - the panel's brightness (dimming after 90 s, PWR "screen off") is applied;
//   - real sound: audio.cpp itself runs, over android_audio.cpp;
//   - the clock is the phone's: local wall time, re-read after every pause;
//   - leaving the app is the board's PWR button (screen off, so the creature
//     can sleep at night), and coming back applies the time spent away, the
//     same way a boot does;
//   - the save is written to app storage on pause and every minute, and
//     atomically, because Android can kill a background app without warning.
#include <SDL.h>
#include <jni.h>
#include <android/log.h>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <string>
#include <vector>
#include "Arduino.h"
#include "Arduino_GFX_Library.h"
#include "Preferences.h"
#include "pet.h"

// --- Arduino runtime globals (main_sdl.cpp defines these on the desktop) ---
uint32_t g_seed = 0xC0FFEE;
FakeSerial Serial;
FakeESP ESP;
FakeWire Wire;
volatile int g_touchX = 0, g_touchY = 0;
volatile bool g_touchDown = false;

// No serial console on a phone.
int FakeSerial::available() { return 0; }
String FakeSerial::readStringUntil(char) { return String(""); }

// the sketch
void setup();
void loop();
extern Arduino_Canvas *gfx;
extern Arduino_CO5300 *panel;
extern Pet pet;
extern bool screenOff;
extern bool focusBlocked;
extern bool battleOpen;
extern uint32_t lastInteract;
void flushBeforePowerLoss(const char *why);
void rtcSetEpoch(uint32_t e);
uint32_t rtcEpoch();
void emuSetClockPaused(bool paused);

#define PANEL 466
#define LOG(...) __android_log_print(ANDROID_LOG_INFO, "TamaPoke", __VA_ARGS__)

static std::string g_savePath;
static std::string g_clockPath;
static int32_t g_clockOffset = 0;   // seconds the player's in-game clock is ahead of the phone's

// --- save -------------------------------------------------------------------
static void persist(const char *why) {
  // Writes to a temporary file and renames it over the save, so being killed
  // mid-write leaves the previous save intact rather than half a file.
  const std::string tmp = g_savePath + ".tmp";
  nvsSave(tmp.c_str());
  if (rename(tmp.c_str(), g_savePath.c_str()) != 0) LOG("save: rename failed (%s)", why);
  FILE *f = fopen(g_clockPath.c_str(), "w");
  if (f) { fprintf(f, "%d\n", (int)g_clockOffset); fclose(f); }
}

// --- clock ------------------------------------------------------------------
// The firmware's clock is LOCAL wall time with no zone (the player sets it on
// the panel), so the phone's local time is handed over as if it were UTC.
static uint32_t phoneLocalEpoch() {
  time_t now = time(nullptr);
  struct tm lt;
  localtime_r(&now, &lt);
  return (uint32_t)(now + lt.tm_gmtoff);
}

// If the player set the clock on the panel, keep their offset from the phone.
static void noteClockOffset() {
  g_clockOffset = (int32_t)(rtcEpoch() - phoneLocalEpoch());
}

static void syncRtc() {
  rtcSetEpoch((uint32_t)((int64_t)phoneLocalEpoch() + g_clockOffset));
}

// --- restart ----------------------------------------------------------------
// ESP.restart() follows a wipe or a save restore, and both need a real reboot:
// the next setup() finishes the job on fresh globals. So save, then ask Java to
// relaunch the app in a new process.
void FakeESP::restart() {
  persist("restart");
  JNIEnv *env = (JNIEnv *)SDL_AndroidGetJNIEnv();
  jobject activity = (jobject)SDL_AndroidGetActivity();
  if (env && activity) {
    jclass cls = env->GetObjectClass(activity);
    jmethodID m = env->GetMethodID(cls, "restartApp", "()V");
    if (m) env->CallVoidMethod(activity, m);
    env->DeleteLocalRef(cls);
    env->DeleteLocalRef(activity);
  }
  exit(0);
}

// --- leaving and coming back --------------------------------------------------
static bool g_away = false;
static bool g_screenWasOff = false;

static void goAway() {
  if (g_away) return;
  g_away = true;
  noteClockOffset();
  // Same as a PWR press on the board: the screen goes off, which is what lets
  // the creature fall asleep if it is night.
  g_screenWasOff = screenOff;
  if (!screenOff) { screenOff = true; pet.setScreenOff(true); }
  uint32_t e = rtcEpoch();
  if (e) pet.lastSeenEpoch = e;
  flushBeforePowerLoss("app paused");
  persist("pause");
  emuSetClockPaused(true);   // no live minutes while away; syncClock counts them on return
}

static void comeBack() {
  if (!g_away) return;
  g_away = false;
  emuSetClockPaused(false);
  syncRtc();
  // The minutes spent away, applied exactly as a boot applies the time the
  // board was off. Not mid-battle: that state is not one a boot ever sees.
  if (!focusBlocked && !battleOpen) pet.syncClock(rtcEpoch());
  if (!g_screenWasOff) {
    screenOff = false;
    pet.setScreenOff(false);
    lastInteract = millis();
  }
}

// --- panel ------------------------------------------------------------------
// A texture that is black outside the round panel and transparent inside, laid
// over the framebuffer. Anti-aliased over one pixel so the edge is not jagged.
static SDL_Texture *makeBezel(SDL_Renderer *ren) {
  std::vector<uint32_t> px(PANEL * PANEL);
  const float c = (PANEL - 1) / 2.0f, r = PANEL / 2.0f;
  for (int y = 0; y < PANEL; y++)
    for (int x = 0; x < PANEL; x++) {
      float d = sqrtf((x - c) * (x - c) + (y - c) * (y - c));
      float a = d - (r - 1.0f);
      a = a < 0 ? 0 : a > 1 ? 1 : a;
      px[y * PANEL + x] = (uint32_t)(a * 255.0f) << 24;   // ARGB, black
    }
  SDL_Texture *t = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, PANEL, PANEL);
  SDL_UpdateTexture(t, nullptr, px.data(), PANEL * 4);
  SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
  return t;
}

// The AMOLED's brightness as a colour multiplier. 180 is the firmware's normal
// level on USB power (which the emulator reports), so that maps to full.
static uint8_t brightnessMod() {
  int b = panel ? panel->brightness : 255;
  int m = b * 255 / 180;
  return (uint8_t)(m > 255 ? 255 : m < 0 ? 0 : m);
}

static int clampPanel(int v) { return v < 0 ? 0 : v >= PANEL ? PANEL - 1 : v; }

int main(int, char **) {
  SDL_SetHint(SDL_HINT_ORIENTATIONS, "Portrait");
  SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
  SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "1");
  SDL_SetHint(SDL_HINT_ANDROID_TRAP_BACK_BUTTON, "1");

  if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS) != 0) { LOG("SDL: %s", SDL_GetError()); return 1; }

  const char *dir = SDL_AndroidGetInternalStoragePath();
  std::string base = dir ? dir : ".";
  g_savePath = base + "/tamapoke.nvs";
  g_clockPath = base + "/clock_offset.txt";
  if (FILE *f = fopen(g_clockPath.c_str(), "r")) {
    int off = 0;
    if (fscanf(f, "%d", &off) == 1) g_clockOffset = off;
    fclose(f);
  }
  nvsLoad(g_savePath.c_str());

  SDL_Window *win = SDL_CreateWindow("TamaPoke", SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED,
                                     0, 0, SDL_WINDOW_FULLSCREEN_DESKTOP | SDL_WINDOW_ALLOW_HIGHDPI);
  SDL_Renderer *ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
  if (!ren) ren = SDL_CreateRenderer(win, -1, 0);
  SDL_RenderSetLogicalSize(ren, PANEL, PANEL);   // letterboxed square, touch mapped to panel pixels
  SDL_Texture *tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGB565, SDL_TEXTUREACCESS_STREAMING, PANEL, PANEL);
  SDL_Texture *bezel = makeBezel(ren);

  syncRtc();   // before setup(): setup() applies the time since the last session
  setup();

  bool run = true;
  uint32_t lastPersist = SDL_GetTicks(), lastOffset = 0;
  int lastMod = -1;
  while (run) {
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
      switch (e.type) {
        case SDL_QUIT:
          run = false;
          break;
        case SDL_APP_WILLENTERBACKGROUND:
        case SDL_APP_TERMINATING:
        case SDL_APP_LOWMEMORY:
          goAway();
          break;
        case SDL_APP_DIDENTERFOREGROUND:
          comeBack();
          break;
        // Every pointer event pulses the touch INT, as the CST9217 does.
        case SDL_MOUSEBUTTONDOWN:
          g_touchX = clampPanel(e.button.x); g_touchY = clampPanel(e.button.y); g_touchDown = true;
          emuFireInterrupt();
          break;
        case SDL_MOUSEBUTTONUP:
          g_touchDown = false;
          emuFireInterrupt();
          break;
        case SDL_MOUSEMOTION:
          if (g_touchDown) {
            g_touchX = clampPanel(e.motion.x); g_touchY = clampPanel(e.motion.y);
            emuFireInterrupt();
          }
          break;
        case SDL_KEYDOWN:
          // Back is the board's PWR button: screen off / on.
          if (e.key.keysym.scancode == SDL_SCANCODE_AC_BACK && !e.key.repeat) {
            screenOff = !screenOff;
            pet.setScreenOff(screenOff);
            if (!screenOff) lastInteract = millis();
          }
          break;
      }
    }
    if (g_away) { SDL_Delay(50); continue; }

    loop();

    uint32_t now = SDL_GetTicks();
    if (now - lastOffset > 1000) { lastOffset = now; noteClockOffset(); }
    if (now - lastPersist > 60000) { lastPersist = now; persist("periodic"); }

    // Redraw on a new frame, and also when only the brightness moved: the
    // firmware dims (and blacks out for PWR) without necessarily drawing.
    uint8_t mod = brightnessMod();
    bool fresh = gfx && gfx->frameReady;
    if (fresh || mod != lastMod) {
      if (fresh) {
        gfx->frameReady = false;
        SDL_UpdateTexture(tex, nullptr, gfx->buffer(), PANEL * 2);
      }
      lastMod = mod;
      SDL_SetTextureColorMod(tex, mod, mod, mod);
      SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
      SDL_RenderClear(ren);
      SDL_RenderCopy(ren, tex, nullptr, nullptr);
      SDL_RenderCopy(ren, bezel, nullptr, nullptr);
      SDL_RenderPresent(ren);
    } else {
      SDL_Delay(5);
    }
  }

  goAway();
  SDL_DestroyTexture(bezel);
  SDL_DestroyTexture(tex);
  SDL_DestroyRenderer(ren);
  SDL_DestroyWindow(win);
  SDL_Quit();
  return 0;
}
