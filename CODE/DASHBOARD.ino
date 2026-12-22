/*
  K10_Dashboard — neon sensor dashboard for the UNIHIKER K10 (320x240 landscape)
  ---------------------------------------------------------------------------
  On-board sensors : AHT20 (temperature, humidity), LTR303 (light)
  External sensor  : DFRobot SEN0515 Fermion ENS160 (AQI, TVOC, eCO2) on I2C 0x53

  Danger alarm: if the temperature or an ENS160 value passes its danger level (ALERT_* below)
  the RGB LEDs flash red and the speaker beeps (repeats every ALERT_REPEAT_MS), on every page.
  DeskBuddy turns red with a danger sign (face page + the small eyes on the dashboard); when it
  starts it jumps to the face page. On the dashboard the panel at fault flashes red.
  Press A or B to silence the beeping (the red light stays until the values are back to normal).

  Hold B: switch dark / light mode (dashboard, DeskBuddy pages; remembered after power-off).
  On the DeskBuddy pages hold B keeps its DeskBuddy action, so switch from another page.

  Pages (button A = next page, hold A = back to the dashboard):
    1. Sensor dashboard
    2. Garden weather page
    3. DeskBuddy face (ESC Labs) — eyes + moods only   (B: change mood)
    4. Retro Game Clock — animated clock faces by TechTalkies
       (github.com/TechTalkies/Retro-Game-Clock, based on Keralots' SmallOLED-PCMonitor),
       time drawn with the DeskBuddy GameClock font. B = next clock face.

  Libraries:
    - unihiker_k10 + TFT_eSPI  -> come with the DFRobot UNIHIKER board package
    - Adafruit GFX Library     -> install from Library Manager (clock faces + DeskBuddy pages)
    - Arduino_JSON             -> install from Library Manager (DeskBuddy weather)
    - DFRobot_ENS160           -> install from Library Manager ("DFRobot_ENS160")

  Wiring SEN0515 -> K10 Gravity I2C port:  VCC->+ (3V3)  GND->-  SCL->C  SDA->D
  (The dashboard still runs without the ENS160 — it shows "NO SENSOR".)
*/

#include "unihiker_k10.h"
#include <TFT_eSPI.h>
#include <DFRobot_ENS160.h>
#include <Preferences.h>
#include <math.h>
#include <WiFi.h>
#include <time.h>
#include "src/rgc/rgc.h"
#include "src/deskbuddy/deskbuddy.h"

// ===================== USER SETTINGS =====================
#define DASH_ROTATION   3        // 1 = landscape, 3 = landscape flipped
#define ENS160_ADDR     0x53     // 0x53 default, 0x52 if SDO pulled low
#define LIGHT_MAX_LUX   2000.0f  // light bar full scale
#define SENSOR_MS       1000     // sensor read interval
#define HISTORY_MS      2000     // eCO2 chart sample interval

// ---- danger levels (alarm = red flashing LEDs + beeps) ----
#define ALERT_TEMP_HIGH   36.0f    // C   (alarm above this)
#define ALERT_TEMP_LOW    5.0f     // C   (alarm below this)
#define ALERT_ECO2        1500     // ppm (ENS160 eCO2: 1500+ = "unhealthy")
#define ALERT_TVOC        2200     // ppb (ENS160 TVOC: 2200+ = "unhealthy")
#define ALERT_AQI         4        // ENS160 AQI-UBA 1..5: alarm at 4 and 5 (AQI above 3)
#define ALERT_SOUND       1        // 0 = only the red light
#define ALERT_REPEAT_MS   30000UL  // beep again every 30 s while the alarm is on
#define ALERT_JUMP        1        // 1 = jump to the DeskBuddy face (red, danger sign) when an alarm starts
#define BEEP_VOLUME_MS    180      // length of each alarm beep

// ---- Retro Game Clock page ----
// ---- Wi-Fi + DeskBuddy (defaults copied from DeskBuddy_GameClock.ino) ----
#define WIFI_SSID       "edison science corner"
#define WIFI_PASS       "eeeeeeee"
#define OWM_API_KEY     "QWERTYUIOP[PJHSSDNMNXCVBN]"   // OpenWeatherMap key
#define OWM_CITY        "Idukki"
#define OWM_COUNTRY     "IN"
#define SOCIAL_FB       "---"      // social page counters (page not shown now, see DB_SHOWN)
#define SOCIAL_IG       "---"
#define SOCIAL_YT       "---"
#define MOOD_LED        1          // K10 RGB LEDs follow the DeskBuddy mood / page colour
#define WEATHER_MS      600000UL   // weather refresh (10 min)
#define TZ_INFO         "IST-5:30"   // POSIX time zone (India). e.g. "GMT0BST,M3.5.0/1,M10.5.0" for UK
#define CLOCK_24H       false        // false = 12-hour clock with AM/PM
#define CLOCK_FPS       20
#define DESKBUDDY_FPS   30
#define GARDEN_FPS      15
// =========================================================

UNIHIKER_K10 k10;
AHT20        aht20;
DFRobot_ENS160_I2C ens160(&Wire, ENS160_ADDR);

Music       music;   // K10 speaker (timer + danger alarm)
// K10 Music::playTone(freq, n) plays n samples at 8 kHz (n is NOT milliseconds)
static void beep(int freq, int ms) { music.playTone(freq, ms * 8); }
TFT_eSPI    tft;
TFT_eSprite spr(&tft);

// ---------- palette (RGB888) ----------
// theme colours (dark / light, switched by holding B - see applyTheme)
uint32_t C_BG     = 0x0D0F2E;
uint32_t C_PANEL  = 0x191C47;
uint32_t C_TRACK  = 0x2A2E66;
uint32_t C_GRID   = 0x34397A;
uint32_t C_MUTED  = 0x8C91D6;
uint32_t C_TEXT   = 0xF2F3FF;      // main text
const uint32_t C_WHITE  = 0xF2F3FF;   // always white (garden page, knobs)
const uint32_t C_PINK   = 0xFF3EA5;
const uint32_t C_PURPLE = 0x8E4DFF;
const uint32_t C_CYAN   = 0x2ED8E8;
const uint32_t C_GREEN  = 0x3BE38B;
const uint32_t C_YELLOW = 0xFFD23F;
const uint32_t C_ORANGE = 0xFF8A3D;
const uint32_t C_RED    = 0xFF4057;

static uint16_t c565(uint32_t c) {
  return tft.color565((c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF);
}
static uint32_t mix(uint32_t a, uint32_t b, float t) {
  if (t < 0) t = 0; if (t > 1) t = 1;
  int r = ((a >> 16) & 0xFF) + (int)((((int)((b >> 16) & 0xFF)) - (int)((a >> 16) & 0xFF)) * t);
  int g = ((a >> 8) & 0xFF)  + (int)((((int)((b >> 8) & 0xFF))  - (int)((a >> 8) & 0xFF)) * t);
  int bl = (a & 0xFF)        + (int)((((int)(b & 0xFF))         - (int)(a & 0xFF)) * t);
  return ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)bl;
}

// ---------- dark / light theme ----------
bool lightMode = false;
static void applyTheme(bool light) {
  lightMode = light;
  if (light) {
    C_BG = 0xE9ECF7; C_PANEL = 0xFFFFFF; C_TRACK = 0xD6DAF0; C_GRID = 0xC3C8E8;
    C_MUTED = 0x6B70A8; C_TEXT = 0x1B1E3D;
  } else {
    C_BG = 0x0D0F2E; C_PANEL = 0x191C47; C_TRACK = 0x2A2E66; C_GRID = 0x34397A;
    C_MUTED = 0x8C91D6; C_TEXT = 0xF2F3FF;
  }
}

static void toggleTheme() {
  applyTheme(!lightMode);
  Preferences pr; pr.begin("k10dash", false); pr.putBool("light", lightMode); pr.end();
  beep(lightMode ? 2093 : 1568, 70);
  Serial.println(lightMode ? "Light mode" : "Dark mode");
}

// ---------- text helper (falls back to the built-in font if bigger fonts are not loaded) ----------
// size: 0 = small (8px), 1 = medium (16px), 2 = large (26px)
static void txt(const char *s, int x, int y, int size, uint32_t col, uint8_t datum) {
  spr.setTextColor(c565(col));
  spr.setTextDatum(datum);
  if (size == 2) {
#ifdef LOAD_FONT4
    spr.setTextSize(1); spr.drawString(s, x, y, 4); return;
#else
    spr.setTextSize(3); spr.drawString(s, x, y, 1); return;
#endif
  }
  if (size == 1) {
#ifdef LOAD_FONT2
    spr.setTextSize(1); spr.drawString(s, x, y, 2); return;
#else
    spr.setTextSize(2); spr.drawString(s, x, y, 1); return;
#endif
  }
  spr.setTextSize(1); spr.drawString(s, x, y, 1);
}

// ---------- widgets ----------
static void panel(int x, int y, int w, int h) {
  spr.fillRoundRect(x, y, w, h, 8, c565(C_PANEL));
}

// 270-degree ring gauge with gradient (c1 -> c2)
static void ring(int cx, int cy, int r, int th, float frac, uint32_t c1, uint32_t c2) {
  if (frac < 0) frac = 0; if (frac > 1) frac = 1;
  int r2 = r * r, ri = r - th, ri2 = ri * ri;
  uint16_t track = c565(C_TRACK);
  for (int y = -r; y <= r; y++) {
    for (int x = -r; x <= r; x++) {
      int d = x * x + y * y;
      if (d > r2 || d < ri2) continue;
      float a = atan2f((float)y, (float)x) * 57.29578f;   // screen coords: clockwise
      float t = a - 135.0f;
      while (t < 0) t += 360.0f;
      if (t > 270.0f) continue;
      float p = t / 270.0f;
      spr.drawPixel(cx + x, cy + y, p <= frac ? c565(mix(c1, c2, p)) : track);
    }
  }
}

// horizontal pill slider with gradient fill and a knob
static void slider(int x, int y, int w, float frac, uint32_t c1, uint32_t c2) {
  if (frac < 0) frac = 0; if (frac > 1) frac = 1;
  const int h = 8;
  spr.fillRoundRect(x, y, w, h, h / 2, c565(C_TRACK));
  int fw = (int)(w * frac);
  for (int i = 0; i < fw; i++) {
    uint16_t c = c565(mix(c1, c2, (float)i / (float)w));
    int top = y, len = h;
    if (i < h / 2) { int k = h / 2 - i; top += k / 2; len -= k; }   // round the left end
    spr.drawFastVLine(x + i, top, len, c);
  }
  int kx = x + fw; if (kx < x + 5) kx = x + 5; if (kx > x + w - 5) kx = x + w - 5;
  spr.fillCircle(kx, y + h / 2, 6, c565(C_WHITE));
  spr.drawCircle(kx, y + h / 2, 6, c565(C_GRID));
  spr.fillCircle(kx, y + h / 2, 3, c565(c2));
}

static void dashedH(int x, int y, int w) {
  uint16_t c = c565(C_GRID);
  for (int i = 0; i < w; i += 4) spr.drawFastHLine(x + i, y, 2, c);
}

// ---------- data ----------
bool  ensOK = false;
uint8_t ensStatus = 3;          // 0 ok, 1 warm-up, 2 initial start-up, 3 none
float tempC = 0, humi = 0, lux = 0;
float aqi = 0, tvoc = 0, eco2 = 0;
// eased display values
float dTemp = 0, dHumi = 0, dLux = 0, dAqi = 0;

const int HIST_N = 28;
float hist[HIST_N];
int   histCount = 0;

static void pushHistory(float v) {
  if (histCount < HIST_N) { hist[histCount++] = v; return; }
  for (int i = 1; i < HIST_N; i++) hist[i - 1] = hist[i];
  hist[HIST_N - 1] = v;
}

static void readSensors() {
  tempC = aht20.getData(AHT20::eAHT20TempC);
  humi  = aht20.getData(AHT20::eAHT20HumiRH);
  lux   = (float)k10.readALS();
  if (ensOK) {
    ens160.setTempAndHum(tempC, humi);   // humidity/temperature compensation
    ensStatus = ens160.getENS160Status();
    aqi  = ens160.getAQI();
    tvoc = ens160.getTVOC();
    eco2 = ens160.getECO2();
  }
}

// ---------- danger alarm ----------
enum { AL_TEMP_HIGH = 1, AL_TEMP_LOW = 2, AL_ECO2 = 4, AL_TVOC = 8, AL_AQI = 16 };
uint8_t  alertFlags = 0;          // what is in danger right now
bool     alertMuted = false;      // A/B pressed: no more beeps until it clears
uint32_t alertNextBurst = 0;
int      alertBeep = -1;          // beep step in the current burst (-1 = idle)
uint32_t alertStepAt = 0;
bool     alertJump = false;

static bool alertBlinkOn() { return (millis() / 250) & 1; }

// warning triangle with "!" (h = height in px), top centre at (cx, top)
static void drawDanger(int cx, int top, int h, uint32_t col, uint32_t mark) {
  int w = h * 115 / 100;
  spr.fillTriangle(cx, top, cx - w / 2, top + h, cx + w / 2, top + h, c565(col));
  int bw = h / 7 < 2 ? 2 : h / 7;
  spr.fillRoundRect(cx - bw / 2, top + h * 33 / 100, bw, h * 38 / 100, bw / 2, c565(mark));
  spr.fillRoundRect(cx - bw / 2, top + h * 78 / 100, bw, bw, bw / 2, c565(mark));
}

// set/clear one flag with hysteresis so it doesn't flicker around the limit
static void alertBit(uint8_t bit, bool over, bool under) {
  if (over) alertFlags |= bit;
  else if (under) alertFlags &= ~bit;
}

static void checkAlerts() {
  uint8_t before = alertFlags;
  alertBit(AL_TEMP_HIGH, tempC > ALERT_TEMP_HIGH, tempC < ALERT_TEMP_HIGH - 1.0f);
  alertBit(AL_TEMP_LOW,  tempC < ALERT_TEMP_LOW,  tempC > ALERT_TEMP_LOW + 1.0f);
  // ENS160 values count in normal operation (0) and initial start-up (2), not during warm-up (1)
  bool ensValid = ensOK && (ensStatus == 0 || ensStatus == 2);
  alertBit(AL_ECO2, ensValid && eco2 >= ALERT_ECO2, !ensValid || eco2 < ALERT_ECO2 - 100);
  alertBit(AL_TVOC, ensValid && tvoc >= ALERT_TVOC, !ensValid || tvoc < ALERT_TVOC - 200);
  alertBit(AL_AQI,  ensValid && aqi  >= ALERT_AQI,  !ensValid || aqi  < ALERT_AQI);

  if (alertFlags & ~before) {             // something new went into danger
    alertMuted = false;
    alertNextBurst = millis();            // beep right away
    alertJump = ALERT_JUMP;               // loop() switches to the DeskBuddy face
    Serial.printf("ALERT: flags=0x%02X temp=%.1f eco2=%.0f tvoc=%.0f aqi=%.0f\n", alertFlags, tempC, eco2, tvoc, aqi);
  }
  if (!alertFlags) { alertMuted = false; alertBeep = -1; }
}

// non-blocking beep pattern: 3 two-tone beeps, then wait ALERT_REPEAT_MS
static void alertSound() {
#if ALERT_SOUND
  uint32_t now = millis();
  if (!alertFlags || alertMuted) { alertBeep = -1; return; }
  if (alertBeep < 0) {
    if ((int32_t)(now - alertNextBurst) < 0) return;
    alertBeep = 0; alertStepAt = now;
  }
  if ((int32_t)(now - alertStepAt) < 0) return;
  beep((alertBeep & 1) ? 1320 : 1760, BEEP_VOLUME_MS);
  alertBeep++;
  alertStepAt = millis() + 90;
  if (alertBeep >= 6) { alertBeep = -1; alertNextBurst = millis() + ALERT_REPEAT_MS; }
#endif
}

static const char *aqiName(int a) {
  switch (a) {
    case 1: return "EXCELLENT";
    case 2: return "GOOD";
    case 3: return "MODERATE";
    case 4: return "POOR";
    case 5: return "UNHEALTHY";
    default: return "--";
  }
}
static uint32_t aqiColor(int a) {
  switch (a) {
    case 1: return C_GREEN;
    case 2: return C_CYAN;
    case 3: return C_YELLOW;
    case 4: return C_ORANGE;
    case 5: return C_RED;
    default: return C_MUTED;
  }
}

// ---------- drawing ----------
// The DeskBuddy face (same animation + mood as the main face page), 1:1 in a 128x64 box.
// Turns red while a danger alarm is on.
static void drawMiniEyes(int x0, int y0) {
  dbRender(DB_FACE);
  uint16_t col = c565(alertFlags ? C_RED : dbAccent(DB_FACE));
  for (int y = 0; y < DB_H; y++) {
    int run = -1;
    for (int x = 0; x <= DB_W; x++) {
      bool on = (x < DB_W) && dbPixel(x, y);
      if (on && run < 0) run = x;
      if (!on && run >= 0) { spr.drawFastHLine(x0 + run, y0 + y, x - run, col); run = -1; }
    }
  }
}

static void drawDashboard() {
  char buf[24];
  spr.fillSprite(c565(C_BG));

  // ---- header ----
  spr.fillRoundRect(6, 5, 12, 12, 3, c565(C_PINK));
  spr.fillRoundRect(9, 8, 6, 6, 2, c565(C_BG));
  txt("ESC LABS  AIR STATION", 24, 4, 1, C_TEXT, TL_DATUM);
  const char *st; uint32_t stc;
  if (alertFlags)          { st = "ALERT";     stc = C_RED; }
  else if (!ensOK)         { st = "NO SENSOR"; stc = C_RED; }
  else if (ensStatus == 0) { st = "LIVE";      stc = C_GREEN; }
  else if (ensStatus == 1) { st = "WARM-UP";   stc = C_YELLOW; }
  else                     { st = "START-UP";  stc = C_ORANGE; }
  txt("A>NEXT", 238, 8, 0, C_MUTED, TR_DATUM);
  spr.fillRoundRect(244, 4, 72, 15, 7, c565(C_PANEL));
  spr.fillCircle(254, 11, 3, c565(stc));
  txt(st, 262, 8, 0, stc, TL_DATUM);

  // ---- AQI ring ----
  panel(4, 24, 104, 108);
  txt("AIR QUALITY", 56, 30, 0, C_MUTED, TC_DATUM);
  int aq = (int)(aqi + 0.5f);
  ring(56, 82, 36, 9, ensOK ? dAqi / 5.0f : 0, C_CYAN, C_PINK);
  snprintf(buf, sizeof(buf), ensOK ? "%d" : "--", aq);
  txt(buf, 56, 72, 2, C_TEXT, TC_DATUM);
  txt("AQI", 56, 98, 0, C_MUTED, TC_DATUM);
  txt(ensOK ? aqiName(aq) : "--", 56, 119, 0, ensOK ? aqiColor(aq) : C_MUTED, TC_DATUM);

  // ---- TVOC / eCO2 + history chart ----
  panel(112, 24, 204, 108);
  txt("TVOC", 122, 30, 0, C_MUTED, TL_DATUM);
  snprintf(buf, sizeof(buf), ensOK ? "%d" : "--", (int)tvoc);
  txt(buf, 122, 40, 1, C_TEXT, TL_DATUM);
  txt("ppb", 122 + spr.textWidth(buf, 2) + 4, 46, 0, C_PINK, TL_DATUM);

  txt("eCO2", 218, 30, 0, C_MUTED, TL_DATUM);
  snprintf(buf, sizeof(buf), ensOK ? "%d" : "--", (int)eco2);
  txt(buf, 218, 40, 1, C_TEXT, TL_DATUM);
  txt("ppm", 218 + spr.textWidth(buf, 2) + 4, 46, 0, C_CYAN, TL_DATUM);

  const int chX = 122, chY = 62, chW = 186, chH = 62;
  for (int i = 0; i <= 3; i++) dashedH(chX, chY + i * chH / 3, chW);
  if (histCount > 0) {
    float vmax = 800;
    for (int i = 0; i < histCount; i++) if (hist[i] > vmax) vmax = hist[i];
    const int bw = 5, gap = (chW - HIST_N * bw) / (HIST_N - 1);
    for (int i = 0; i < histCount; i++) {
      int bh = (int)((hist[i] - 400.0f) / (vmax - 400.0f) * (chH - 2));
      if (bh < 2) bh = 2;
      int bx = chX + i * (bw + gap);
      int by = chY + chH - bh;
      for (int yy = 0; yy < bh; yy++) {
        uint16_t c = c565(mix(C_PINK, C_PURPLE, (float)yy / (float)chH));
        spr.drawFastHLine(bx, by + yy, bw, c);
      }
    }
  }

  // ---- temperature ring ----
  panel(4, 136, 76, 100);
  txt("TEMP", 42, 142, 0, C_MUTED, TC_DATUM);
  ring(42, 190, 28, 7, (dTemp + 10.0f) / 60.0f, C_CYAN, C_PINK);   // -10..50 C
  snprintf(buf, sizeof(buf), "%.1f", dTemp);
  txt(buf, 42, 183, 1, C_TEXT, TC_DATUM);
  txt("C", 42, 222, 0, C_PINK, TC_DATUM);

  // ---- humidity ring ----
  panel(84, 136, 76, 100);
  txt("HUMIDITY", 122, 142, 0, C_MUTED, TC_DATUM);
  ring(122, 190, 28, 7, dHumi / 100.0f, C_PURPLE, C_CYAN);
  snprintf(buf, sizeof(buf), "%.0f", dHumi);
  txt(buf, 122, 183, 1, C_TEXT, TC_DATUM);
  txt("%RH", 122, 222, 0, C_CYAN, TC_DATUM);

  // ---- light slider + little DeskBuddy eyes ----
  panel(164, 136, 152, 100);
  txt("LIGHT", 172, 142, 0, C_MUTED, TL_DATUM);
  snprintf(buf, sizeof(buf), "%.0f lx", dLux);
  txt(buf, 308, 142, 0, C_TEXT, TR_DATUM);
  slider(172, 154, 136, logf(1.0f + dLux) / logf(1.0f + LIGHT_MAX_LUX), C_PURPLE, C_YELLOW);
  drawMiniEyes(176, 168);
  if (alertFlags) drawDanger(302, 214, 18, C_RED, C_PANEL);

  // ---- danger: flash the panel(s) at fault ----
  if (alertFlags && alertBlinkOn()) {
    uint16_t r = c565(C_RED);
    if (alertFlags & (AL_TEMP_HIGH | AL_TEMP_LOW)) { spr.drawRoundRect(4, 136, 76, 100, 8, r); spr.drawRoundRect(5, 137, 74, 98, 7, r); }
    if (alertFlags & AL_AQI)                       { spr.drawRoundRect(4, 24, 104, 108, 8, r); spr.drawRoundRect(5, 25, 102, 106, 7, r); }
    if (alertFlags & (AL_ECO2 | AL_TVOC))          { spr.drawRoundRect(112, 24, 204, 108, 8, r); spr.drawRoundRect(113, 25, 202, 106, 7, r); }
  }

  spr.pushSprite(0, 0);
}

// ---------- pages ----------
// page 0 = dashboard, 1 = garden weather, 2.. = DeskBuddy pages (DB_SHOWN), last = retro game clock
const int PAGE_DASHBOARD = 0;
const int PAGE_GARDEN    = 1;
const int PAGE_DB_FIRST  = 2;
// DeskBuddy pages shown on the K10 (add DB_CLOCK, DB_WEATHER, DB_WORLD, DB_SOCIAL back here if wanted)
const int DB_SHOWN[]     = { DB_FACE };
const int DB_SHOWN_COUNT = sizeof(DB_SHOWN) / sizeof(DB_SHOWN[0]);
const int PAGE_DB_LAST   = PAGE_DB_FIRST + DB_SHOWN_COUNT - 1;
const int PAGE_CLOCK     = PAGE_DB_LAST + 1;
const int PAGE_COUNT     = PAGE_CLOCK + 1;
int      page = PAGE_DASHBOARD;
uint32_t toastUntil = 0;           // show clock-face name briefly after switching

static bool isDeskBuddy(int p) { return p >= PAGE_DB_FIRST && p <= PAGE_DB_LAST; }
static int  dbOf(int p)        { return DB_SHOWN[p - PAGE_DB_FIRST]; }   // K10 page -> DeskBuddy page

// Scale the 160x128 clock frame to the full 320x240 screen, add a toast, push.
static void drawClockPage() {
  const uint16_t *f = rgcFrame();
  const int W = spr.width(), H = spr.height();
  static int16_t xmap[320];
  static bool mapped = false;
  if (!mapped) {
    for (int x = 0; x < W && x < 320; x++) xmap[x] = (int16_t)(x * RGC_WIDTH / W);
    mapped = true;
  }
  for (int y = 0; y < H; y++) {
    const uint16_t *src = f + (y * RGC_HEIGHT / H) * RGC_WIDTH;
    for (int x = 0; x < W; x++) spr.drawPixel(x, y, src[xmap[x]]);
  }
  if ((int32_t)(toastUntil - millis()) > 0) {
    const char *name = rgcStyleName();
    int tw = spr.textWidth(name, 2) + 24;
    spr.fillRoundRect((W - tw) / 2, 6, tw, 22, 11, c565(C_PANEL));
    spr.drawRoundRect((W - tw) / 2, 6, tw, 22, 11, c565(C_PINK));
    txt(name, W / 2, 9, 1, C_TEXT, TC_DATUM);
  }
  spr.pushSprite(0, 0);
}

// DeskBuddy 128x64 page -> 320x160 (2.5x, smoothed edges) in the page colour,
// with a title bar and a hint line.
static void drawDeskBuddyPage(int p) {
  const int dbp = dbOf(p);
  dbRender(dbp);
  const bool danger = alertFlags != 0;
  const uint32_t acc = danger ? C_RED : dbAccent(dbp);

  spr.fillSprite(c565(C_BG));
  // 5 coverage levels: background -> page colour
  uint16_t lut[5];
  for (int i = 0; i < 5; i++) lut[i] = c565(mix(C_BG, acc, i / 4.0f));
  // each output pixel covers 2/5 of a canvas pixel
  static uint8_t i0[320], w0[320];
  static bool ready = false;
  if (!ready) {
    for (int o = 0; o < 320; o++) { int u = 2 * o; i0[o] = u / 5; int r = u % 5; w0[o] = (5 - r) < 2 ? (5 - r) : 2; }
    ready = true;
  }
  const int OY = 40;
  for (int oy = 0; oy < 160; oy++) {
    int sy = i0[oy], wy0 = w0[oy], wy1 = 2 - wy0;
    for (int ox = 0; ox < 320; ox++) {
      int sx = i0[ox], wx0 = w0[ox], wx1 = 2 - wx0;
      int c = wx0 * wy0 * dbPixel(sx, sy);
      if (wy1) c += wx0 * wy1 * dbPixel(sx, sy + 1);
      if (wx1) { c += wx1 * wy0 * dbPixel(sx + 1, sy); if (wy1) c += wx1 * wy1 * dbPixel(sx + 1, sy + 1); }
      if (c) spr.drawPixel(ox, OY + oy, lut[c]);
    }
  }

  // danger: big warning sign above the eyes (+ flashing red frame)
  if (danger) {
    drawDanger(160, 4, 34, C_RED, C_BG);
    if (alertBlinkOn()) { spr.drawRoundRect(0, 0, 320, 240, 10, c565(C_RED)); spr.drawRoundRect(1, 1, 318, 238, 9, c565(C_RED)); spr.drawRoundRect(2, 2, 316, 236, 8, c565(C_RED)); }
  }

  // face page: only the eyes, no labels
  if (dbp == DB_FACE) { spr.pushSprite(0, 0); return; }

  // title bar + page dots
  spr.fillRoundRect(6, 8, 10, 10, 3, c565(acc));
  char title[32];
  snprintf(title, sizeof(title), "DESKBUDDY  %s", dbPageTitle(dbp));
  txt(title, 22, 5, 1, C_TEXT, TL_DATUM);
  for (int i = 0; i < DB_SHOWN_COUNT; i++)
    spr.fillCircle(306 - (DB_SHOWN_COUNT - 1 - i) * 9, 13, 3, c565(PAGE_DB_FIRST + i == p ? acc : C_TRACK));
  txt(dbPageHint(dbp), 160, 222, 0, C_MUTED, TC_DATUM);

  spr.pushSprite(0, 0);
}

// ============================================================================
//  GARDEN WEATHER PAGE  (misty mountains, glass cards, swaying potted plants)
// ============================================================================
TFT_eSprite gardenBg(&tft);        // static background, rendered once
bool        gardenBgReady = false;

static uint16_t blend565(uint16_t a, uint16_t b, float t) {   // a -> b by t
  int ar = (a >> 11) & 31, ag = (a >> 5) & 63, ab = a & 31;
  int br = (b >> 11) & 31, bg = (b >> 5) & 63, bb = b & 31;
  return (uint16_t)(((ar + (int)((br - ar) * t)) << 11) | ((ag + (int)((bg - ag) * t)) << 5) | (ab + (int)((bb - ab) * t)));
}

// darkened "glass" card: blends every pixel inside a rounded rect toward a tint
static void glassCard(TFT_eSprite &s, int x, int y, int w, int h, int r) {
  const uint16_t tint = c565(0x1A1E24);
  for (int yy = 0; yy < h; yy++) {
    for (int xx = 0; xx < w; xx++) {
      int dx = 0, dy = 0;
      if (xx < r) dx = r - xx; else if (xx >= w - r) dx = xx - (w - r - 1);
      if (yy < r) dy = r - yy; else if (yy >= h - r) dy = yy - (h - r - 1);
      if (dx * dx + dy * dy > r * r) continue;
      uint16_t c = s.readPixel(x + xx, y + yy);
      s.drawPixel(x + xx, y + yy, blend565(c, tint, 0.72f));
    }
  }
}

static void drawGardenBackground(TFT_eSprite &s) {
  const int W = s.width(), H = s.height();
  // sky
  for (int y = 0; y < H; y++)
    s.drawFastHLine(0, y, W, c565(mix(0x7D8996, 0xD2D7DC, (float)y / 200.0f)));
  // far and near mountains
  for (int x = 0; x < W; x++) {
    float fx = x / (float)W;
    int far  = 98 + (int)(24 * sinf(fx * 6.0f + 1.0f) + 9 * sinf(fx * 19.0f));
    int near = 150 + (int)(16 * sinf(fx * 4.5f + 3.0f) + 6 * sinf(fx * 23.0f + 2.0f));
    for (int y = far; y < H; y++) {
      uint32_t c = mix(0xA4AEB8, 0x8C97A2, (float)(y - far) / 70.0f);
      if (far < 92 && y < far + (92 - far) / 2 + 2) c = mix(0xF2F4F6, 0xD5DBE0, (float)(y - far) / 8.0f);   // snow cap
      s.drawPixel(x, y, c565(c));
    }
    for (int y = near; y < H; y++) s.drawPixel(x, y, c565(mix(0x6F7B87, 0x515C67, (float)(y - near) / 60.0f)));
  }
  // shelf the plants stand on
  s.fillRect(0, 230, W, 10, c565(0x3B4047));
  s.drawFastHLine(0, 230, W, c565(0x5A616B));

  // glass cards
  glassCard(s, 12, 12, 150, 112, 8);     // time / weather
  glassCard(s, 12, 132, 150, 36, 8);     // forecast
  for (int i = 0; i < 4; i++) glassCard(s, 170, 12 + i * 40, 138, 34, 8);
}

// ---------- small vector icons ----------
static void iconSun(int cx, int cy, int r, uint32_t col) {
  for (int i = 0; i < 8; i++) {
    float a = i * 0.785398f;
    spr.drawLine(cx + (int)(cosf(a) * (r + 2)), cy + (int)(sinf(a) * (r + 2)),
                 cx + (int)(cosf(a) * (r + 5)), cy + (int)(sinf(a) * (r + 5)), c565(col));
  }
  spr.fillCircle(cx, cy, r, c565(col));
}
static void iconCloud(int cx, int cy, int s, uint32_t col) {      // s = size unit
  uint16_t c = c565(col);
  spr.fillCircle(cx - s, cy, s, c);
  spr.fillCircle(cx + s, cy, s, c);
  spr.fillCircle(cx, cy - s / 2, (s * 13) / 10, c);
  spr.fillRoundRect(cx - 2 * s, cy, 4 * s, s, s / 2, c);
}
static void iconWeather(const char *w, int cx, int cy, int s) {    // s = scale (1 small, 3 big)
  String m = w;
  if (m == "Clear") { iconSun(cx, cy, 4 * s, 0xFFD04A); return; }
  if (m == "Clouds" || m == "Loading" || m == "") {
    iconSun(cx + 3 * s, cy - 3 * s, 3 * s, 0xFFC93C);
    iconCloud(cx - s, cy + s, 3 * s, 0xF4F6F8);
    return;
  }
  iconCloud(cx, cy - s, 3 * s, (m == "Thunderstorm") ? 0xB8C0CA : 0xE6EAEE);
  if (m == "Thunderstorm") {
    spr.fillTriangle(cx, cy + 2 * s, cx - 2 * s, cy + 6 * s, cx + s, cy + 5 * s, c565(0xFFD04A));
  } else if (m == "Rain" || m == "Drizzle") {
    for (int i = -1; i <= 1; i++)
      spr.drawLine(cx + i * 3 * s, cy + 3 * s, cx + i * 3 * s - s, cy + 6 * s, c565(0x5AB0F0));
  } else if (m == "Snow") {
    for (int i = -1; i <= 1; i++) spr.fillCircle(cx + i * 3 * s, cy + 4 * s, s, c565(0xFFFFFF));
  }
}
static void iconThermo(int cx, int cy, uint32_t col) {
  spr.drawRoundRect(cx - 2, cy - 8, 5, 12, 2, c565(col));
  spr.fillRect(cx, cy - 3, 1, 6, c565(col));
  spr.fillCircle(cx, cy + 5, 3, c565(col));
}
static void iconDrop(int cx, int cy, uint32_t col) {
  spr.fillTriangle(cx, cy - 8, cx - 5, cy + 1, cx + 5, cy + 1, c565(col));
  spr.fillCircle(cx, cy + 2, 5, c565(col));
}
static void iconWind(int cx, int cy, uint32_t col) {
  uint16_t c = c565(col);
  spr.drawFastHLine(cx - 8, cy - 4, 12, c); spr.drawCircle(cx + 5, cy - 6, 2, c);
  spr.drawFastHLine(cx - 8, cy,     15, c);
  spr.drawFastHLine(cx - 8, cy + 4, 10, c); spr.drawCircle(cx + 3, cy + 6, 2, c);
}

// sensor row: icon + bar + value
static void gardenRow(int i, float frac, uint32_t col, const char *val) {
  int y = 12 + i * 40, cy = y + 17;
  switch (i) {
    case 0: iconSun(186, cy, 4, col); break;
    case 1: iconThermo(186, cy, col); break;
    case 2: iconDrop(186, cy, col); break;
    case 3: iconWind(186, cy, col); break;
  }
  if (frac < 0) frac = 0; if (frac > 1) frac = 1;
  const int bx = 200, bw = 56;
  spr.fillRoundRect(bx, cy - 3, bw, 7, 3, c565(0xD5D9DE));
  int fw = (int)(bw * frac);
  if (fw > 6) spr.fillRoundRect(bx, cy - 3, fw, 7, 3, c565(col));
  txt(val, 302, cy - 3, 0, C_WHITE, TR_DATUM);
}

// ---------- potted plants ----------
static void pot(int cx, int top, int w, int h, uint32_t col) {
  spr.fillRect(cx - w / 2 - 2, top, w + 4, 3, c565(mix(col, 0xFFFFFF, 0.15f)));
  spr.fillTriangle(cx - w / 2, top + 3, cx + w / 2, top + 3, cx + w / 2 - 3, top + h, c565(col));
  spr.fillTriangle(cx - w / 2, top + 3, cx - w / 2 + 3, top + h, cx + w / 2 - 3, top + h, c565(col));
  spr.drawFastVLine(cx + w / 2 - 4, top + 4, h - 5, c565(mix(col, 0x000000, 0.15f)));
}
static void blade(int x0, int y0, float ang, int len, int wid, uint32_t col) {   // pointed leaf
  float dx = sinf(ang), dy = -cosf(ang);
  int tx = x0 + (int)(dx * len), ty = y0 + (int)(dy * len);
  spr.fillTriangle(x0 - wid, y0, x0 + wid, y0, tx, ty, c565(col));
}
static void leafOval(int x, int y, int rx, int ry, uint32_t col) {
  spr.fillEllipse(x, y, rx, ry, c565(col));
  spr.drawLine(x - rx + 2, y, x + rx - 2, y, c565(mix(col, 0x000000, 0.25f)));
}

static void drawPlants(uint32_t t) {
  const int base = 230;
  float sw = sinf(t / 900.0f);         // gentle sway
  float sw2 = sinf(t / 700.0f + 1.3f);

  // 1. aloe / grass in a white square pot
  {
    int cx = 40;
    for (int i = -3; i <= 3; i++)
      blade(cx + i * 2, base - 16, i * 0.28f + sw * 0.05f, 26 - abs(i) * 2, 2, (i & 1) ? 0x6FAE4E : 0x8CC765);
    spr.fillRect(cx - 9, base - 16, 18, 16, c565(0xEDEDED));
    spr.drawFastVLine(cx + 7, base - 15, 14, c565(0xC9C9C9));
  }
  // 2. round-leaf plant in a terracotta pot
  {
    int cx = 100;
    const float a[6] = { -0.9f, -0.5f, -0.15f, 0.2f, 0.55f, 0.95f };
    const int   l[6] = { 22, 30, 36, 34, 28, 22 };
    for (int i = 0; i < 6; i++) {
      float ang = a[i] + sw2 * 0.06f;
      int tx = cx + (int)(sinf(ang) * l[i]), ty = base - 16 - (int)(cosf(ang) * l[i]);
      spr.drawLine(cx, base - 16, tx, ty, c565(0x3F7A3A));
      leafOval(tx, ty, 7, 5, (i & 1) ? 0x4E9A45 : 0x63B256);
    }
    pot(cx, base - 17, 20, 17, 0xC8693F);
  }
  // 3. snake plant in a white pot
  {
    int cx = 160;
    const float a[5] = { -0.28f, -0.12f, 0.02f, 0.16f, 0.3f };
    const int   l[5] = { 30, 40, 46, 38, 28 };
    for (int i = 0; i < 5; i++) {
      blade(cx - 6 + i * 3, base - 15, a[i] + sw * 0.03f, l[i], 3, 0x3F7D45);
      blade(cx - 6 + i * 3, base - 15, a[i] + sw * 0.03f, l[i] - 6, 1, 0xC9D36A);   // yellow edge stripe
    }
    pot(cx, base - 16, 18, 16, 0xF0F0F0);
  }
  // 4. cactus in a grey pot
  {
    int cx = 220;
    int lean = (int)(sw2 * 1.5f);
    spr.fillRoundRect(cx - 6 + lean, base - 50, 12, 36, 6, c565(0x79B85B));
    spr.fillRoundRect(cx - 16 + lean, base - 38, 8, 16, 4, c565(0x79B85B));
    spr.fillRect(cx - 10 + lean, base - 27, 5, 5, c565(0x79B85B));
    spr.fillRoundRect(cx + 8 + lean, base - 44, 8, 18, 4, c565(0x6AA84F));
    spr.fillRect(cx + 5 + lean, base - 31, 5, 5, c565(0x6AA84F));
    for (int y = base - 46; y < base - 18; y += 6) spr.drawPixel(cx + lean, y, c565(0xE8F2D0));
    spr.fillCircle(cx + lean, base - 51, 3, c565(0xF06A8A));   // little flower
    pot(cx, base - 16, 22, 16, 0x8C949C);
  }
  // 5. monstera-like big leaves in a terracotta pot
  {
    int cx = 280;
    const float a[5] = { -0.85f, -0.35f, 0.05f, 0.45f, 0.9f };
    const int   l[5] = { 26, 34, 40, 34, 26 };
    for (int i = 0; i < 5; i++) {
      float ang = a[i] + sw * 0.07f;
      int tx = cx + (int)(sinf(ang) * l[i]), ty = base - 16 - (int)(cosf(ang) * l[i]);
      spr.drawLine(cx, base - 16, tx, ty, c565(0x2F6B34));
      spr.fillCircle(tx, ty, 10, c565((i & 1) ? 0x2F7D3A : 0x3E9147));
      spr.drawLine(tx - 6, ty - 3, tx + 6, ty + 3, c565(0x24592B));   // leaf splits
      spr.drawLine(tx - 6, ty + 3, tx + 4, ty - 4, c565(0x24592B));
    }
    pot(cx, base - 17, 22, 17, 0xB85C36);
  }
}

static void drawGardenPage() {
  uint32_t now = millis();
  // background: copy the pre-rendered image (or draw it each frame without PSRAM)
  if (gardenBgReady) {
    size_t bytes = (size_t)spr.width() * spr.height() * 2;
    memcpy(spr.getPointer(), gardenBg.getPointer(), bytes);
  } else {
    drawGardenBackground(spr);
  }

  // ---- time + weather card ----
  iconWeather(dbWeatherMain(), 87, 36, 3);
  struct tm t;
  char buf[24];
  if (getLocalTime(&t, 0) && t.tm_year > 120) {
    int hh = t.tm_hour;
    if (!CLOCK_24H) {                                   // 12-hour with AM/PM tag
      hh %= 12; if (hh == 0) hh = 12;
      txt(t.tm_hour < 12 ? "AM" : "PM", 154, 18, 0, C_WHITE, TR_DATUM);
    }
    snprintf(buf, sizeof(buf), "%02d:%02d:%02d", hh, t.tm_min, t.tm_sec);
    txt(buf, 87, 64, 2, C_WHITE, TC_DATUM);
    strftime(buf, sizeof(buf), "%a, %b %d", &t);
    txt(buf, 87, 96, 1, C_WHITE, TC_DATUM);
  } else {
    txt("--:--:--", 87, 64, 2, C_WHITE, TC_DATUM);
    txt(WiFi.status() == WL_CONNECTED ? "Syncing time..." : "No Wi-Fi", 87, 96, 1, 0xC8CCD8, TC_DATUM);
  }

  // ---- forecast row: now + next 3 days ----
  for (int i = 0; i < 4; i++) {
    int cx = 31 + i * 37;
    const char *ic = (i == 0) ? dbWeatherMain() : dbForecastIcon(i - 1);
    const char *dn = (i == 0) ? "Now" : dbForecastDay(i - 1);
    iconWeather(ic, cx, 145, 1);
    txt((dn && dn[0]) ? dn : "--", cx, 157, 0, C_WHITE, TC_DATUM);
  }

  // ---- sensor rows ----
  snprintf(buf, sizeof(buf), "%.0fLux", dLux);
  gardenRow(0, logf(1.0f + dLux) / logf(1.0f + LIGHT_MAX_LUX), 0xF5C542, buf);
  snprintf(buf, sizeof(buf), "%.0f%cC", dTemp, 247);
  gardenRow(1, (dTemp + 10.0f) / 55.0f, 0xF07B3F, buf);
  snprintf(buf, sizeof(buf), "%.0f%%", dHumi);
  gardenRow(2, dHumi / 100.0f, 0x4FC3B5, buf);
  float ws = dbWindSpeed();
  if (ws >= 0) snprintf(buf, sizeof(buf), "%.1fM/S", ws); else snprintf(buf, sizeof(buf), "--M/S");
  gardenRow(3, ws < 0 ? 0 : ws / 15.0f, 0x4A8FE0, buf);

  drawPlants(now);
  spr.pushSprite(0, 0);
}

static void goPage(int p) {
  page = p;
  if (page == PAGE_CLOCK) {
    rgcResetAnimation();
    toastUntil = millis() + 1500;
  }
}

// A: tap = next page, hold = dashboard.   B: page action (tap / hold)
static void handleButtons() {
  static bool lastA = false, lastB = false, aLong = false, bLong = false;
  static uint32_t aDown = 0, bDown = 0;
  const uint32_t HOLD_MS = 800;
  uint32_t now = millis();
  bool a = k10.buttonA->isPressed();
  bool b = k10.buttonB->isPressed();

  // while the alarm is beeping, the first press of A or B only silences it
  if (alertFlags && !alertMuted && ((a && !lastA) || (b && !lastB))) {
    alertMuted = true;
    if (a && !lastA) { aDown = now; aLong = true; }
    if (b && !lastB) { bDown = now; bLong = true; }
    lastA = a; lastB = b;
    return;
  }

  if (a && !lastA) { aDown = now; aLong = false; }
  if (a && lastA && !aLong && now - aDown >= HOLD_MS) { aLong = true; goPage(PAGE_DASHBOARD); }
  if (!a && lastA && !aLong) goPage((page + 1) % PAGE_COUNT);

  if (b && !lastB) { bDown = now; bLong = false; }
  if (b && lastB && !bLong && now - bDown >= HOLD_MS) {
    bLong = true;
    if (isDeskBuddy(page)) dbButtonB(dbOf(page), true);
    else toggleTheme();                         // hold B: dark / light mode
  }
  if (!b && lastB && !bLong) {
    if (page == PAGE_CLOCK) { rgcNextStyle(); toastUntil = now + 1500; }
    else if (isDeskBuddy(page)) dbButtonB(dbOf(page), false);
  }
  lastA = a;
  lastB = b;
}

// K10 RGB LEDs: DeskBuddy mood / page colour with the original "breathing"
static void updateMoodLed() {
  static uint32_t last = 0;
  static bool ledOff = false;
  uint32_t now = millis();
  if (now - last < 50) return;
  last = now;
  if (alertFlags) {                                   // danger: flash red on every page
    uint8_t r = alertBlinkOn() ? 255 : 0;
    k10.rgb->write(-1, r, 0, 0);
    ledOff = false;
    return;
  }
#if MOOD_LED
  if (!isDeskBuddy(page)) {
    if (!ledOff) { k10.rgb->write(-1, 0, 0, 0); ledOff = true; }
    return;
  }
  ledOff = false;
  uint32_t c = dbAccent(dbOf(page));
  float br = (sinf(now / 900.0f) * 0.35f + 0.65f) * 0.4f;
  k10.rgb->write(-1, (uint8_t)(((c >> 16) & 0xFF) * br), (uint8_t)(((c >> 8) & 0xFF) * br), (uint8_t)((c & 0xFF) * br));
#else
  if (!ledOff) { k10.rgb->write(-1, 0, 0, 0); ledOff = true; }
#endif
}

static void timerAlarm() {
  for (int i = 0; i < 3; i++) {
    k10.rgb->write(-1, 220, 0, 0);
    beep(988, 150);
    k10.rgb->write(-1, 0, 0, 0);
    delay(120);
  }
}

// ---------- setup / loop ----------
void setup() {
  Serial.begin(115200);

  k10.begin();               // board power, IO expander, backlight
  k10.initScreen(2);
  aht20.begin();

  {                                             // remember dark / light mode
    Preferences pr; pr.begin("k10dash", true);
    applyTheme(pr.getBool("light", false));
    pr.end();
  }

  tft.init();
  tft.setRotation(DASH_ROTATION);
  tft.fillScreen(TFT_BLACK);

  spr.setColorDepth(16);
  if (spr.createSprite(tft.width(), tft.height()) == nullptr) {
    spr.setColorDepth(8);                       // fallback if PSRAM is off
    spr.createSprite(tft.width(), tft.height());
    Serial.println("16-bit sprite failed, using 8-bit");
  }
  // pre-render the garden page background (needs PSRAM; otherwise drawn per frame)
  gardenBg.setColorDepth(spr.getColorDepth());
  if (spr.getColorDepth() == 16 && gardenBg.createSprite(tft.width(), tft.height()) != nullptr) {
    drawGardenBackground(gardenBg);
    gardenBgReady = true;
  }

  ensOK = (ens160.begin() == 0);
  if (ensOK) {
    ens160.setPWRMode(ENS160_STANDARD_MODE);
    Serial.println("ENS160 found");
  } else {
    ensStatus = 3;
    Serial.println("ENS160 not found - check wiring / address");
  }

  // Wi-Fi + NTP for the clock page (non-blocking: the clock shows
  // "Syncing time..." until the time arrives)
  rgcBegin(CLOCK_24H);
  dbBegin(OWM_CITY, OWM_COUNTRY, OWM_API_KEY, SOCIAL_FB, SOCIAL_IG, SOCIAL_YT);
  if (strlen(WIFI_SSID) > 0 && strcmp(WIFI_SSID, "YOUR_WIFI_NAME") != 0) {
    WiFi.mode(WIFI_STA);
    WiFi.begin(WIFI_SSID, WIFI_PASS);
    configTzTime(TZ_INFO, "pool.ntp.org", "time.google.com");
  } else {
    Serial.println("Set WIFI_SSID / WIFI_PASS to get the time for the clock page");
  }

  readSensors();
  dTemp = tempC; dHumi = humi; dLux = lux; dAqi = aqi;
}

void loop() {
  static uint32_t lastRead = 0, lastHist = 0, lastClockFrame = 0;
  uint32_t now = millis();

  // sensors + danger alarm run on every page
  if (now - lastRead >= SENSOR_MS) {
    lastRead = now;
    readSensors();
    checkAlerts();
  }
  alertSound();
  if (alertJump) { alertJump = false; goPage(PAGE_DB_FIRST); }

  handleButtons();
  bool wifiUp = (WiFi.status() == WL_CONNECTED);
  rgcSetWifiConnected(wifiUp);

  // DeskBuddy weather: first fetch as soon as Wi-Fi is up, then every 10 min
  static bool weatherOnce = false;
  static uint32_t lastWeather = 0;
  if (wifiUp && (!weatherOnce || now - lastWeather > WEATHER_MS)) {
    weatherOnce = true;
    lastWeather = now;
    dbUpdateWeather();
  }
  // countdown timer runs in the background; jump to it when it finishes
  if (dbTick()) {
    for (int i = 0; i < DB_SHOWN_COUNT; i++) if (DB_SHOWN[i] == DB_TIMER) page = PAGE_DB_FIRST + i;
    drawDeskBuddyPage(page);
    timerAlarm();
  }
  updateMoodLed();

  if (page == PAGE_GARDEN) {
    static uint32_t lastG = 0;
    dTemp += (tempC - dTemp) * 0.15f;
    dHumi += (humi  - dHumi) * 0.15f;
    dLux  += (lux   - dLux)  * 0.15f;
    if (now - lastG >= 1000 / GARDEN_FPS) { lastG = now; drawGardenPage(); }
    return;
  }

  if (isDeskBuddy(page)) {
    static uint32_t lastDb = 0;
    if (now - lastDb >= 1000 / DESKBUDDY_FPS) {
      lastDb = now;
      drawDeskBuddyPage(page);
    }
    return;
  }

  if (page == PAGE_CLOCK) {
    if (now - lastClockFrame >= 1000 / CLOCK_FPS) {
      lastClockFrame = now;
      rgcRender();
      drawClockPage();
    }
    return;
  }

  if (now - lastHist >= HISTORY_MS) {
    lastHist = now;
    if (ensOK && eco2 > 0) pushHistory(eco2);
  }

  // smooth the displayed values so gauges glide instead of jumping
  const float k = 0.15f;
  dTemp += (tempC - dTemp) * k;
  dHumi += (humi  - dHumi) * k;
  dLux  += (lux   - dLux)  * k;
  dAqi  += (aqi   - dAqi)  * k;

  drawDashboard();
}
