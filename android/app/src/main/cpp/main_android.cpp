// TamaPoke on an Android phone: the real firmware (TamaPoke.ino and its
// modules, unmodified), with the desktop emulator's hardware layer
// (tools/emu) and SDL drawing it laid out for a tall phone screen.
//
// Layout:
//   - The MAIN screen is laid out for the phone: phone_ui.inc's panel sits at
//     the bottom, under the thumbs (straight care bars, the four care buttons,
//     the tile arrows, a PWR button); the game's scene, header and creature
//     (its top 312 px) fill the width right above it; the sky's colour carries
//     on up to the top of the screen. Taps on the scene go to the game as they
//     are; a panel button is delivered as a tap on the game's own button, so
//     the firmware handles it exactly as on the board.
//   - Every other screen (menus, battles, the Pokedex...) is the game's
//     466x466 frame, full width, centred on the page colour. Screens drawn for
//     the round glass (black corners) are shown round; full scenes, square.
//
// Phone behaviour (see the comments where each is done):
//   - the clock is the phone's local time, re-read after every pause;
//   - leaving the app is the board's PWR button (screen off, so the creature
//     can sleep at night), and coming back applies the time away like a boot;
//   - the save is written on pause and every minute, atomically;
//   - game sound effects also vibrate (android_audio.cpp passes them on);
//   - on pause, reminders are scheduled for when a need will run low.
#include <SDL.h>
#include <jni.h>
#include <android/log.h>
#include <atomic>
#include <cstdarg>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <string>
#include <vector>
#include "Arduino.h"
#include "Arduino_GFX_Library.h"
#include "Preferences.h"
#include "i18n.h"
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
extern Lang gLang;

// phone_ui.inc, compiled inside the sketch
#define PHONE_PANEL_W 466
#define PHONE_PANEL_H 420
enum { PHONE_HIT_NONE = 0, PHONE_HIT_PREV = 1, PHONE_HIT_NEXT = 2, PHONE_HIT_PWR = 3, PHONE_HIT_BTN0 = 100 };
bool phoneHomeLayout();
bool phoneNight();
bool phoneScreenOff();
void phoneButtonCenter(int i, int *x, int *y);
const uint16_t *phoneDrawPanel();
int phonePanelHit(int x, int y);
void phoneTile(int dir);
void phonePower();
int phoneReminderPlan(int *mins, int *kinds, int max, char *name, size_t nameLen);

// android_audio.cpp: the last sound effect the game asked for, for the vibrator
extern std::atomic<int> g_hapticSfx;
// the sketch draws its own care arcs and buttons only while this is false
extern bool phonePanelActive;

#define PANEL 466
#define SCENE_ROWS 312   // where the main screen's own lower panel starts
#define LOG(...) __android_log_print(ANDROID_LOG_INFO, "TamaPoke", __VA_ARGS__)

static std::string g_savePath;
static std::string g_clockPath;
static int32_t g_clockOffset = 0;   // seconds the player's in-game clock is ahead of the phone's

// --- Java side (MainActivity) --------------------------------------------------
static void javaCall(const char *method, const char *sig, ...) {
  JNIEnv *env = (JNIEnv *)SDL_AndroidGetJNIEnv();
  jobject activity = (jobject)SDL_AndroidGetActivity();
  if (!env || !activity) return;
  jclass cls = env->GetObjectClass(activity);
  jmethodID m = env->GetMethodID(cls, method, sig);
  if (m) {
    va_list args;
    va_start(args, sig);
    env->CallVoidMethodV(activity, m, args);
    va_end(args);
  }
  if (env->ExceptionCheck()) env->ExceptionClear();
  env->DeleteLocalRef(cls);
  env->DeleteLocalRef(activity);
}

static void vibrateFor(int sfx) { javaCall("vibrate", "(I)V", (jint)sfx); }

static void scheduleReminders() {
  int mins[4], kinds[4];
  char name[32] = "";
  int n = phoneReminderPlan(mins, kinds, 4, name, sizeof(name));
  JNIEnv *env = (JNIEnv *)SDL_AndroidGetJNIEnv();
  if (!env) return;
  jintArray jm = env->NewIntArray(n), jk = env->NewIntArray(n);
  env->SetIntArrayRegion(jm, 0, n, mins);
  env->SetIntArrayRegion(jk, 0, n, kinds);
  jstring jn = env->NewStringUTF(name);
  javaCall("scheduleReminders", "([I[ILjava/lang/String;I)V", jm, jk, jn, (jint)gLang);
  env->DeleteLocalRef(jm);
  env->DeleteLocalRef(jk);
  env->DeleteLocalRef(jn);
}

static void cancelReminders() { javaCall("cancelReminders", "()V"); }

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
  javaCall("restartApp", "()V");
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
  if (!screenOff) phonePower();
  uint32_t e = rtcEpoch();
  if (e) pet.lastSeenEpoch = e;
  flushBeforePowerLoss("app paused");
  persist("pause");
  scheduleReminders();
  emuSetClockPaused(true);   // no live minutes while away; syncClock counts them on return
}

static void comeBack() {
  if (!g_away) return;
  g_away = false;
  cancelReminders();
  emuSetClockPaused(false);
  syncRtc();
  // The minutes spent away, applied exactly as a boot applies the time the
  // board was off. Not mid-battle: that state is not one a boot ever sees.
  if (!focusBlocked && !battleOpen) pet.syncClock(rtcEpoch());
  if (!g_screenWasOff && screenOff) phonePower();
}

// --- touch --------------------------------------------------------------------
// Real touches, and taps the app makes on the game's behalf (a panel button is
// a tap on the game's own button). A made-up tap is a press, a short hold and a
// release, each a separate touch interrupt, as the CST9217 delivers them.
struct FakeTap { int x, y; uint32_t downAt; bool active; };
static FakeTap g_fake = {0, 0, 0, false};

static void touchDown(int x, int y) {
  g_touchX = x < 0 ? 0 : x >= PANEL ? PANEL - 1 : x;
  g_touchY = y < 0 ? 0 : y >= PANEL ? PANEL - 1 : y;
  g_touchDown = true;
  emuFireInterrupt();
}
static void touchUp() {
  g_touchDown = false;
  emuFireInterrupt();
}
static void fakeTap(int x, int y) {
  touchDown(x, y);
  g_fake = {x, y, SDL_GetTicks(), true};
}
static void fakeTapPump() {
  if (g_fake.active && SDL_GetTicks() - g_fake.downAt > 70) {
    touchUp();
    g_fake.active = false;
  }
}

// --- screen layout ---------------------------------------------------------------
struct Layout {
  bool home;
  SDL_Rect game;     // where the game's frame (or its top SCENE_ROWS rows) goes
  SDL_Rect panel;    // where the phone panel goes (home only)
  float scale;       // screen pixels per game pixel
};

static Layout layoutFor(int w, int h, bool home) {
  Layout l{};
  l.scale = (float)w / PANEL;
  int sceneH = (int)(SCENE_ROWS * l.scale + 0.5f);
  int panelH = (int)(PHONE_PANEL_H * l.scale + 0.5f);
  // A screen too short for scene + panel (a tablet held sideways) keeps the
  // game's own square frame everywhere.
  l.home = home && sceneH + panelH <= h;
  if (l.home) {
    int margin = (h - sceneH - panelH) / 8;   // a little air under the panel
    l.panel = {0, h - panelH - margin, w, panelH};
    l.game = {0, l.panel.y - sceneH, w, sceneH};
  } else {
    int side = w < h ? w : h;
    l.scale = (float)side / PANEL;
    l.game = {(w - side) / 2, (h - side) / 2, side, side};
  }
  return l;
}

// Screens drawn for the round glass leave the corners black; those are shown
// round, on the page colour, rather than as a square with four black corners.
static bool roundFrame(const uint16_t *fb) {
  return fb[0] == 0 && fb[PANEL - 1] == 0 && fb[PANEL * (PANEL - 1)] == 0 &&
         fb[PANEL * PANEL - 1] == 0;
}

// A texture that is the page colour outside the circle and clear inside,
// anti-aliased over one pixel.
static SDL_Texture *makeBezel(SDL_Renderer *ren) {
  SDL_Texture *t = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, PANEL, PANEL);
  std::vector<uint32_t> px(PANEL * PANEL);
  const float c = (PANEL - 1) / 2.0f, r = PANEL / 2.0f;
  for (int y = 0; y < PANEL; y++)
    for (int x = 0; x < PANEL; x++) {
      float d = sqrtf((x - c) * (x - c) + (y - c) * (y - c));
      float a = d - (r - 1.0f);
      a = a < 0 ? 0 : a > 1 ? 1 : a;
      px[y * PANEL + x] = ((uint32_t)(a * 255.0f) << 24) | 0xFFFFFF;   // white, tinted per frame
    }
  SDL_UpdateTexture(t, nullptr, px.data(), PANEL * 4);
  SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
  return t;
}

// The average colour of the scene's top row: the sky, carried up the screen.
static void skyColour(const uint16_t *fb, Uint8 *r, Uint8 *g, Uint8 *b) {
  uint32_t sr = 0, sg = 0, sb = 0;
  for (int x = 0; x < PANEL; x++) {
    uint16_t c = fb[x];
    sr += ((c >> 11) & 31) * 255 / 31;
    sg += ((c >> 5) & 63) * 255 / 63;
    sb += (c & 31) * 255 / 31;
  }
  *r = (Uint8)(sr / PANEL);
  *g = (Uint8)(sg / PANEL);
  *b = (Uint8)(sb / PANEL);
}

static bool inside(const SDL_Rect &r, int x, int y) {
  return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h;
}

// The AMOLED's brightness as a colour multiplier. 180 is the firmware's normal
// level on USB power (which the emulator reports), so that maps to full.
static uint8_t brightnessMod() {
  int b = panel ? panel->brightness : 255;
  int m = b * 255 / 180;
  return (uint8_t)(m > 255 ? 255 : m < 0 ? 0 : m);
}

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
  SDL_Texture *tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGB565, SDL_TEXTUREACCESS_STREAMING, PANEL, PANEL);
  SDL_Texture *panelTex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGB565, SDL_TEXTUREACCESS_STREAMING,
                                            PHONE_PANEL_W, PHONE_PANEL_H);
  SDL_Texture *bezel = makeBezel(ren);

  syncRtc();   // before setup(): setup() applies the time since the last session
  setup();
  cancelReminders();   // the player is here: anything scheduled last time is moot

  bool run = true;
  uint32_t lastPersist = SDL_GetTicks(), lastOffset = 0;
  int lastMod = -1;
  bool lastHome = false, dirty = true;
  // Which part of the screen the finger went down on; it keeps it until it lifts,
  // so a swipe that starts on the scene stays a swipe even if it leaves it.
  enum { OWNER_NONE, OWNER_GAME, OWNER_PANEL } owner = OWNER_NONE;
  int panelHitDown = PHONE_HIT_NONE;

  while (run) {
    int outW, outH, winW, winH;
    SDL_GetRendererOutputSize(ren, &outW, &outH);
    SDL_GetWindowSize(win, &winW, &winH);
    const float toOut = winW ? (float)outW / winW : 1.0f;   // event coords -> render coords
    Layout lay = layoutFor(outW, outH, phoneHomeLayout());
    phonePanelActive = lay.home;

    auto gameXY = [&](int ex, int ey, int *gx, int *gy) {
      float x = ex * toOut - lay.game.x, y = ey * toOut - lay.game.y;
      *gx = (int)(x / lay.scale);
      *gy = (int)(y / lay.scale);
    };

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
          dirty = true;
          break;
        case SDL_MOUSEBUTTONDOWN: {
          if (g_fake.active) break;
          int ox = (int)(e.button.x * toOut), oy = (int)(e.button.y * toOut);
          if (lay.home && inside(lay.panel, ox, oy) && !phoneScreenOff()) {
            owner = OWNER_PANEL;
            panelHitDown = phonePanelHit((int)((ox - lay.panel.x) / lay.scale),
                                         (int)((oy - lay.panel.y) / lay.scale));
          } else if (lay.home && !inside(lay.game, ox, oy)) {
            // the empty page between scene and panel: a tap there wakes a dark
            // screen, as a touch anywhere on the board's glass does
            if (phoneScreenOff()) fakeTap(PANEL / 2, 150);
            owner = OWNER_NONE;
          } else {
            owner = OWNER_GAME;
            int gx, gy;
            gameXY(e.button.x, e.button.y, &gx, &gy);
            touchDown(gx, gy);
          }
          break;
        }
        case SDL_MOUSEMOTION:
          if (owner == OWNER_GAME && g_touchDown) {
            int gx, gy;
            gameXY(e.motion.x, e.motion.y, &gx, &gy);
            g_touchX = gx < 0 ? 0 : gx >= PANEL ? PANEL - 1 : gx;
            g_touchY = gy < 0 ? 0 : gy >= PANEL ? PANEL - 1 : gy;
            emuFireInterrupt();
          }
          break;
        case SDL_MOUSEBUTTONUP: {
          if (owner == OWNER_GAME) touchUp();
          if (owner == OWNER_PANEL) {
            int ox = (int)(e.button.x * toOut), oy = (int)(e.button.y * toOut);
            int hit = phonePanelHit((int)((ox - lay.panel.x) / lay.scale),
                                    (int)((oy - lay.panel.y) / lay.scale));
            if (hit == panelHitDown) {   // a tap, not a finger sliding off a button
              if (hit >= PHONE_HIT_BTN0) {
                int bx, by;
                phoneButtonCenter(hit - PHONE_HIT_BTN0, &bx, &by);
                fakeTap(bx, by);
              } else if (hit == PHONE_HIT_PREV) {
                phoneTile(-1);
              } else if (hit == PHONE_HIT_NEXT) {
                phoneTile(1);
              } else if (hit == PHONE_HIT_PWR) {
                phonePower();
                vibrateFor(-1);   // the others make a game sound, which vibrates
              }
            }
          }
          owner = OWNER_NONE;
          break;
        }
        case SDL_KEYDOWN:
          // Back is the board's PWR button: screen off / on.
          if (e.key.keysym.scancode == SDL_SCANCODE_AC_BACK && !e.key.repeat) phonePower();
          break;
      }
    }
    if (g_away) { SDL_Delay(50); continue; }

    fakeTapPump();
    loop();

    int sfx = g_hapticSfx.exchange(-2);
    if (sfx >= 0) vibrateFor(sfx);

    uint32_t now = SDL_GetTicks();
    if (now - lastOffset > 1000) { lastOffset = now; noteClockOffset(); }
    if (now - lastPersist > 60000) { lastPersist = now; persist("periodic"); }

    // Redraw on a new frame, a layout change, or when only the brightness moved:
    // the firmware dims (and blacks out for PWR) without necessarily drawing.
    uint8_t mod = brightnessMod();
    bool fresh = gfx && gfx->frameReady;
    if (fresh || mod != lastMod || lay.home != lastHome || dirty) {
      if (fresh) {
        gfx->frameReady = false;
        SDL_UpdateTexture(tex, nullptr, gfx->buffer(), PANEL * 2);
      }
      lastMod = mod;
      lastHome = lay.home;
      dirty = false;
      const uint16_t *fb = gfx->buffer();
      const bool night = phoneNight();
      // the page around the game is the game's own background colour
      const Uint8 pr = night ? 0x14 : 0xF2, pg = night ? 0x18 : 0xEF, pb = night ? 0x28 : 0xE1;
      SDL_SetRenderDrawColor(ren, pr * mod / 255, pg * mod / 255, pb * mod / 255, 255);
      SDL_RenderClear(ren);
      SDL_SetTextureColorMod(tex, mod, mod, mod);
      if (lay.home) {
        // the sky above the scene, then the scene, then the panel
        Uint8 sr, sg, sb;
        skyColour(fb, &sr, &sg, &sb);
        SDL_SetRenderDrawColor(ren, sr * mod / 255, sg * mod / 255, sb * mod / 255, 255);
        SDL_Rect sky = {0, 0, outW, lay.game.y};
        SDL_RenderFillRect(ren, &sky);
        SDL_Rect src = {0, 0, PANEL, SCENE_ROWS};
        SDL_RenderCopy(ren, tex, &src, &lay.game);
        SDL_UpdateTexture(panelTex, nullptr, phoneDrawPanel(), PHONE_PANEL_W * 2);
        SDL_SetTextureColorMod(panelTex, mod, mod, mod);
        SDL_RenderCopy(ren, panelTex, nullptr, &lay.panel);
      } else {
        SDL_RenderCopy(ren, tex, nullptr, &lay.game);
        if (roundFrame(fb)) {
          SDL_SetTextureColorMod(bezel, pr * mod / 255, pg * mod / 255, pb * mod / 255);
          SDL_RenderCopy(ren, bezel, nullptr, &lay.game);
        }
      }
      SDL_RenderPresent(ren);
    } else {
      SDL_Delay(5);
    }
  }

  goAway();
  SDL_DestroyTexture(bezel);
  SDL_DestroyTexture(panelTex);
  SDL_DestroyTexture(tex);
  SDL_DestroyRenderer(ren);
  SDL_DestroyWindow(win);
  SDL_Quit();
  return 0;
}
