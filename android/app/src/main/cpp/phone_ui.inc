// ---------------------------------------------------------------------------
// Phone layer of the Android app. NOT part of the firmware: CMakeLists.txt
// appends this file to the end of the generated sketch.cpp, so it compiles in
// the sketch's own translation unit and can use what the board build keeps
// file-local (UiCanvas, drawMap, the button table, the care colours). TamaPoke.ino
// itself is untouched; the build only wraps its drawBars()/drawButtons() pair in
// `if (!phonePanelActive)` (see CMakeLists.txt), since this panel replaces them.
//
// What it gives main_android.cpp:
//   - whether the frame on screen is the main screen, which the phone lays out
//     as a tall screen: the scene on top, this panel underneath;
//   - the panel itself (care bars as straight bars, the four care buttons, the
//     tile arrows and a PWR button), drawn with the game's own fonts and icons;
//   - what a tap on the panel means, and the actions behind it;
//   - when to remind the player, for the notifications.
// ---------------------------------------------------------------------------

#define PHONE_PANEL_W 466
#define PHONE_PANEL_H 420

enum {
  PHONE_HIT_NONE = 0,
  PHONE_HIT_PREV = 1,    // tile to the left (party)
  PHONE_HIT_NEXT = 2,    // tile to the right (explore)
  PHONE_HIT_PWR = 3,     // the board's PWR button: screen off / on
  PHONE_HIT_BTN0 = 100,  // + BTN_FOOD .. BTN_TRAIN
};

// panel geometry, in panel pixels (same scale as the game's 466 px)
#define PH_BAR_Y0 22
#define PH_BAR_PITCH 50
#define PH_BAR_X 150
#define PH_BAR_W 290
#define PH_BAR_H 22
#define PH_BTN_Y 268
#define PH_BTN_HALF 46
#define PH_NAV_Y 352
#define PH_NAV_H 54
#define PH_NAV_W 160
#define PH_PWR_R 30

static int phoneBtnX(int i) { return PHONE_PANEL_W * (2 * i + 1) / (2 * BTN_COUNT); }

// The main screen, with nothing of its own over the lower panel. Everything
// else (menus, battles, the egg, a ceremony) is shown whole, as on the board.
bool phoneHomeLayout() {
  return uiCurrentScreen() == SCR_MAIN && !pet.isEgg() && pet.ceremony == CER_NONE;
}

bool phoneNight() { return gNight; }
bool phoneScreenOff() { return screenOff; }

void phoneButtonCenter(int i, int *x, int *y) {
  *x = buttons[i].cx;
  *y = buttons[i].cy;
}

static void phoneCentered(const char *s, int cx, int y, int size, uint16_t col) {
  gfx->setTextColor(col);
  gfx->setTextSize(size);
  gfx->setCursor(cx - (int)strlen(s) * 3 * size, y);
  gfx->print(s);
}

static void phonePowerIcon(int cx, int cy, uint16_t col) {
  // an open ring with a bar through the gap: the usual power symbol
  for (int a = 40; a <= 320; a += 2) {
    float r = (float)(a - 90) * 0.01745329f;
    gfx->fillCircle(cx + (int)(cosf(r) * 13), cy + (int)(sinf(r) * 13), 2, col);
  }
  gfx->fillRoundRect(cx - 2, cy - 18, 5, 18, 2, col);
}

// Draws the panel and returns its RGB565 pixels (PHONE_PANEL_W x PHONE_PANEL_H).
const uint16_t *phoneDrawPanel() {
  static UiCanvas *canvas = nullptr;
  if (!canvas) canvas = new UiCanvas(PHONE_PANEL_W, PHONE_PANEL_H, panel);
  Arduino_Canvas *game = gfx;
  gfx = canvas;   // every drawing helper below writes to gfx

  const uint16_t bg = gNight ? UI_BG_NIGHT : UI_BG_DAY;
  const uint16_t ink = inkColor();
  gfx->fillScreen(bg);

  // care bars: label, track, fill (same colours and warning threshold as the arcs)
  static const int CARE_STR[4] = { S_BAR_FOOD, S_BAR_JOY, S_BAR_ENE, S_BAR_HYG };
  const uint8_t val[4] = { pet.fullness, pet.joy, pet.energy, pet.hygiene };
  for (int i = 0; i < 4; i++) {
    int y = PH_BAR_Y0 + i * PH_BAR_PITCH;
    gfx->setTextColor(val[i] < CARE_LOW ? UI_BAR_BAD : ink);
    gfx->setTextSize(2);
    gfx->setCursor(26, y + 3);
    gfx->print(T((StrId)CARE_STR[i]));
    gfx->fillRoundRect(PH_BAR_X, y, PH_BAR_W, PH_BAR_H, PH_BAR_H / 2, UI_TRACK);
    int w = PH_BAR_W * (int)val[i] / 100;
    if (w > 0) {
      if (w < PH_BAR_H) w = PH_BAR_H;
      gfx->fillRoundRect(PH_BAR_X, y, w, PH_BAR_H, PH_BAR_H / 2, CARE_COL[i]);
    }
  }

  // the four care buttons, drawn the way drawButtons() draws them, only bigger
  const uint16_t tint[BTN_COUNT]   = { C565(255, 230, 224), C565(255, 244, 204),
                                       C565(220, 238, 255), C565(226, 232, 248) };
  const uint16_t accent[BTN_COUNT] = { C565(232, 110, 96), C565(232, 180, 60),
                                       C565(90, 160, 220), C565(110, 128, 190) };
  for (int i = 0; i < BTN_COUNT; i++) {
    bool off = uiButtonDisabled(i);
    int cx = phoneBtnX(i), cy = PH_BTN_Y;
    int bx = cx - PH_BTN_HALF, by = cy - PH_BTN_HALF, bs = 2 * PH_BTN_HALF;
    if (!pet.sleeping) {
      gfx->fillRoundRect(bx + 1, by + 5, bs, bs, 20, gNight ? C565(8, 10, 20) : C565(150, 144, 128));
      gfx->fillRoundRect(bx, by, bs, bs, 20, tint[i]);
      gfx->fillRoundRect(bx + 5, by + 4, bs - 10, bs / 2 - 5, 15, UI_WHITE);
      gfx->drawRoundRect(bx + 1, by + 1, bs - 2, bs - 2, 19, accent[i]);
    }
    gfx->drawRoundRect(bx, by, bs, bs, 20, ink);
    if (!off) drawMap(buttons[i].icon, 16, cx - 32, cy - 32, 4, false);
  }

  // tile arrows either side of the PWR button
  char left[28], right[28];
  snprintf(left, sizeof(left), "< %s", T(S_PARTY));
  snprintf(right, sizeof(right), "%s >", T(S_EXPLORE));
  const uint16_t pill = gNight ? C565(36, 42, 64) : UI_TRACK;
  gfx->fillRoundRect(14, PH_NAV_Y, PH_NAV_W, PH_NAV_H, PH_NAV_H / 2, pill);
  gfx->fillRoundRect(PHONE_PANEL_W - 14 - PH_NAV_W, PH_NAV_Y, PH_NAV_W, PH_NAV_H, PH_NAV_H / 2, pill);
  phoneCentered(left, 14 + PH_NAV_W / 2, PH_NAV_Y + 20, 2, ink);
  phoneCentered(right, PHONE_PANEL_W - 14 - PH_NAV_W / 2, PH_NAV_Y + 20, 2, ink);
  gfx->fillCircle(CX, PH_NAV_Y + PH_NAV_H / 2, PH_PWR_R, pill);
  phonePowerIcon(CX, PH_NAV_Y + PH_NAV_H / 2 + 2, ink);

  gfx = game;
  return canvas->getFramebuffer();
}

// What a tap at panel pixel (x, y) is.
int phonePanelHit(int x, int y) {
  if (y >= PH_BTN_Y - PH_BTN_HALF - 6 && y <= PH_BTN_Y + PH_BTN_HALF + 6) {
    for (int i = 0; i < BTN_COUNT; i++)
      if (abs(x - phoneBtnX(i)) <= PH_BTN_HALF + 6) return PHONE_HIT_BTN0 + i;
    return PHONE_HIT_NONE;
  }
  if (y >= PH_NAV_Y - 8 && y <= PH_NAV_Y + PH_NAV_H + 8) {
    int dx = x - CX, dy = y - (PH_NAV_Y + PH_NAV_H / 2);
    if (dx * dx + dy * dy <= (PH_PWR_R + 10) * (PH_PWR_R + 10)) return PHONE_HIT_PWR;
    if (x <= 14 + PH_NAV_W + 10) return PHONE_HIT_PREV;
    if (x >= PHONE_PANEL_W - 24 - PH_NAV_W) return PHONE_HIT_NEXT;
  }
  return PHONE_HIT_NONE;
}

void phoneTile(int dir) {
  sfxPlay(SFX_TAP);
  uiTileGo(TILE_PET + (dir < 0 ? -1 : 1));
}

// The board's PWR short press, as loop() handles it.
void phonePower() {
  screenOff = !screenOff;
  pet.setScreenOff(screenOff);   // asleep only if it is also night
  if (!screenOff) lastInteract = millis();
}

// ---- reminders ----------------------------------------------------------------
// How the needs fall while the app is closed is Pet::syncClock: awake, food
// -2/min and the rest -1/min, none below 15; asleep, too slowly and with floors
// too high to ever reach the warning line. So the warning (CARE_LOW, the same
// line that turns a bar's label red) is simple arithmetic from where they stand.
enum { REMIND_FOOD = 1, REMIND_JOY, REMIND_ENERGY, REMIND_HYGIENE, REMIND_MISS = 9 };

// Fills up to `max` (minutes from now, kind) pairs; returns how many.
int phoneReminderPlan(int *mins, int *kinds, int max, char *name, size_t nameLen) {
  if (max < 2 || pet.isEgg() || pet.ceremony != CER_NONE || pet.awaitingStarter()) return 0;
  const DexEntry &d = DEX_TBL[pet.speciesId];
  snprintf(name, nameLen, "%s", pet.nick[0] ? pet.nick : d.name);
  int n = 0;
  int soonest = -1;
  if (!pet.sleeping) {
    const int stat[4] = { pet.fullness, pet.joy, pet.energy, pet.hygiene };
    const int rate[4] = { 2, 1, pet.weight > 50 ? 2 : 1, 1 };
    int best = 0;
    for (int i = 0; i < 4; i++) {
      // already low when the app closed: give the player half an hour anyway
      int t = stat[i] > CARE_LOW ? (stat[i] - CARE_LOW + rate[i] - 1) / rate[i] : 30;
      if (t < 15) t = 15;
      if (soonest < 0 || t < soonest) { soonest = t; best = i; }
    }
    mins[n] = soonest;
    kinds[n] = REMIND_FOOD + best;
    n++;
  }
  // and one later, if it is still waiting
  int later = soonest < 0 ? 8 * 60 : soonest + 3 * 60;
  mins[n] = later;
  kinds[n] = REMIND_MISS;
  n++;
  return n;
}
