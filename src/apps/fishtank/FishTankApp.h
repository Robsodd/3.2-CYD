#ifndef FISH_APP_H
#define FISH_APP_H

#include <Arduino.h>
#include <Preferences.h>
#include <TFT_eSPI.h>
#include <math.h>
#include "Config.h"

extern TFT_eSPI tft;
extern AppState currentApp;
extern bool fishtank_initialized;
extern std::vector<IrisInstance> monitorInstances;
extern bool get_mapped_touch(int16_t &outX, int16_t &outY);

enum Species {
  SPECIES_FISH = 0,
  SPECIES_JELLYFISH = 1,
  SPECIES_SEAHORSE = 2
};

struct FishData {
  Species species;
  float x, y;
  float tx, ty;
  float speed;
  bool facing_right;
  int base_w, base_h;
  float anim_tick;
  float anim_speed;
};

struct BubbleData {
  float x, y;
  int r;
  float speed;
  float phase;
};

static TFT_eSprite fishSpr = TFT_eSprite(&tft);
static bool fish_sprite_ready = false;
static uint32_t last_fish_frame = 0;

int fish_zoom = 256;
int fish_count = 3;
String last_fed_date = "";
FishData fishes[11];
BubbleData bubbles[6];

static int ft_hours = 0;
static int ft_minutes = 0;
bool clock_initialized = false;

void deinit_fish_app() {
  if (fish_sprite_ready) {
    fishSpr.deleteSprite();
    fish_sprite_ready = false;
  }
  clock_initialized = false;
}

void process_fish_feeding(String currentDate) {
  Preferences prefs;
  prefs.begin("fishtank", false);

  last_fed_date = prefs.getString("last_fed", "");
  fish_zoom = prefs.getInt("zoom", 256);
  fish_count = prefs.getInt("count", 3);

  if (currentDate != last_fed_date && currentDate != "") {
    fish_zoom += 30;
    if (fish_zoom >= 512) {
      fish_zoom = 256;
      if (fish_count < 11) fish_count++;
    }
    prefs.putString("last_fed", currentDate);
    prefs.putInt("zoom", fish_zoom);
    prefs.putInt("count", fish_count);
  }
  prefs.end();
}

void update_fishtank_time(int hours, int minutes) {
  ft_hours = hours;
  ft_minutes = minutes;
}

// ==========================================
// PROCEDURAL BACKGROUND & ENVIRONMENT
// ==========================================
static uint16_t getWaterColorAtY(int y) {
  if (y < 45)  return tft.color565(0, 145, 255); // Bright surface blue
  if (y < 95)  return tft.color565(0, 110, 255); // Upper-mid blue
  if (y < 145) return tft.color565(0, 72, 220);  // Mid-deep blue
  if (y < 190) return tft.color565(0, 40, 175);  // Deep blue
  return tft.color565(0, 20, 120);               // Abyss blue
}

static void drawAquariumBackground(uint32_t t) {
  // 1. Layered blue water bands with gentle wavy transitions
  for (int y = 0; y < 240; y++) {
    int waveOffset = (int)(sin((t * 0.0015f) + (y * 0.05f)) * 4.0f);
    fishSpr.drawFastHLine(0, y, 320, getWaterColorAtY(y + waveOffset));
  }

  // 2. Subtle angled sunbeams
  uint16_t rayCol = tft.color565(40, 180, 255);
  for (int i = 0; i < 3; i++) {
    int topX = 35 + (i * 105) + (int)(sin((t * 0.0008f) + i * 2.0f) * 12.0f);
    int topW = 14 + (i % 2) * 6;
    int botX = topX + 38;
    int botW = topW + 18;
    int rayH = 75;

    for (int y = 0; y < rayH; y += 2) {
      int curX = map(y, 0, rayH, topX, botX);
      int curW = map(y, 0, rayH, topW, botW);
      if (y < 45 || (y % 4 == 0)) {
        fishSpr.drawFastHLine(curX, y, curW, rayCol);
      }
    }
  }

  // 3. Rippling water surface shimmer along the top
  uint16_t surfBright = tft.color565(140, 225, 255);
  uint16_t surfMid    = tft.color565(60, 185, 255);
  for (int x = 0; x < 320; x++) {
    int surfY = 5 + (int)(sin((x * 0.06f) + (t * 0.004f)) * 2.5f);
    fishSpr.drawFastVLine(x, 0, surfY, surfMid);
    fishSpr.drawPixel(x, surfY, surfBright);
  }

  // 4. Yellow sandy seabed
  uint16_t sandMain   = tft.color565(245, 205, 55);
  uint16_t sandBright = tft.color565(255, 235, 110);
  uint16_t sandShade  = tft.color565(205, 160, 35);

  for (int x = 0; x < 320; x++) {
    int duneY = 210 + (int)(sin(x * 0.03f) * 5.0f + cos(x * 0.015f) * 4.0f);
    fishSpr.drawFastVLine(x, duneY, 240 - duneY, sandMain);
    fishSpr.drawPixel(x, duneY, sandBright);
    fishSpr.drawPixel(x, duneY + 1, sandBright);
  }

  fishSpr.fillEllipse(45, 226, 5, 2, sandShade);
  fishSpr.fillEllipse(130, 231, 6, 2, sandShade);
  fishSpr.fillEllipse(215, 224, 4, 2, sandShade);
  fishSpr.fillEllipse(285, 232, 5, 2, sandShade);

  // 5. Swaying seaweed fronds
  int weedX[4] = {24, 46, 272, 296};
  int weedH[4] = {48, 34, 42, 54};
  uint16_t weedCol = tft.color565(20, 165, 70);
  for (int i = 0; i < 4; i++) {
    int baseY = 216;
    for (int s = 0; s < weedH[i]; s += 4) {
      float sway = sin((t * 0.002f) + i + (s * 0.12f)) * (s * 0.12f);
      fishSpr.fillCircle(weedX[i] + (int)sway, baseY - s, 3, weedCol);
    }
  }
}

// ==========================================
// 7-SEGMENT CLOCK (ACTIVE SEGMENTS ONLY)
// ==========================================
// Bit order: 0=A(Top), 1=B(TopR), 2=C(BotR), 3=D(Bot), 4=E(BotL), 5=F(TopL), 6=G(Mid)
static const uint8_t segMap[10] = {
  0b00111111, // 0
  0b00000110, // 1
  0b01011011, // 2
  0b01001111, // 3
  0b01100110, // 4
  0b01101101, // 5
  0b01111101, // 6
  0b00000111, // 7
  0b01111111, // 8
  0b01101111  // 9
};

static void draw7SegDigit(int x, int y, int w, int h, int t, int digit, uint16_t col) {
  if (digit < 0 || digit > 9) return;
  uint8_t m = segMap[digit];
  int halfH = h / 2;
  int vSegH = halfH - t - (t / 2) - 1;

  if (m & (1 << 0)) fishSpr.fillRoundRect(x + t + 1, y, w - 2 * t - 2, t, 3, col);                      // A (Top)
  if (m & (1 << 1)) fishSpr.fillRoundRect(x + w - t, y + t + 1, t, vSegH, 3, col);                      // B (Top-Right)
  if (m & (1 << 2)) fishSpr.fillRoundRect(x + w - t, y + halfH + (t / 2) + 1, t, vSegH, 3, col);        // C (Bot-Right)
  if (m & (1 << 3)) fishSpr.fillRoundRect(x + t + 1, y + h - t, w - 2 * t - 2, t, 3, col);              // D (Bottom)
  if (m & (1 << 4)) fishSpr.fillRoundRect(x, y + halfH + (t / 2) + 1, t, vSegH, 3, col);                // E (Bot-Left)
  if (m & (1 << 5)) fishSpr.fillRoundRect(x, y + t + 1, t, vSegH, 3, col);                              // F (Top-Left)
  if (m & (1 << 6)) fishSpr.fillRoundRect(x + t + 1, y + halfH - (t / 2), w - 2 * t - 2, t, 3, col);    // G (Middle)
}

static void drawAquariumClock() {
  uint16_t digitCol = TFT_WHITE;
  int dW = 48, dH = 88, thick = 8;
  int startX = 41, startY = 72; // Centered horizontally & vertically in the water

  int h1 = (ft_hours / 10) % 10;
  int h2 = ft_hours % 10;
  int m1 = (ft_minutes / 10) % 10;
  int m2 = ft_minutes % 10;

  draw7SegDigit(startX,       startY, dW, dH, thick, h1, digitCol);
  draw7SegDigit(startX + 58,  startY, dW, dH, thick, h2, digitCol);

    fishSpr.fillCircle(160, startY + 28, 4, digitCol);
    fishSpr.fillCircle(160, startY + 60, 4, digitCol);
    //   // Blinking colon
    //   if ((millis() / 500) % 2 == 0) {
    //     fishSpr.fillCircle(160, startY + 28, 4, digitCol);
    //     fishSpr.fillCircle(160, startY + 60, 4, digitCol);
    //   }

  draw7SegDigit(startX + 132, startY, dW, dH, thick, m1, digitCol);
  draw7SegDigit(startX + 190, startY, dW, dH, thick, m2, digitCol);
}

// ==========================================
// CREATURES & BUBBLES
// ==========================================
static void initCreature(int index, bool is_parent, int scale_pct, Species species) {
  FishData &f = fishes[index];
  f.species = species;
  f.x = 30 + (rand() % 240);
  f.y = 35 + (rand() % 140);
  f.tx = f.x;
  f.ty = f.y;
  f.facing_right = (rand() % 2) == 0;
  f.anim_tick = rand() % 100;

  if (species == SPECIES_FISH) {
    f.base_w = (44 * scale_pct) / 100;
    f.base_h = (22 * scale_pct) / 100;
    f.speed = is_parent ? 1.1f : 1.6f;
    f.anim_speed = is_parent ? 0.22f : 0.30f;
  } else if (species == SPECIES_JELLYFISH) {
    f.base_w = (36 * scale_pct) / 100;
    f.base_h = (44 * scale_pct) / 100;
    f.speed = 0.6f;
    f.anim_speed = 0.12f;
  } else {
    f.base_w = (26 * scale_pct) / 100;
    f.base_h = (52 * scale_pct) / 100;
    f.speed = 0.8f;
    f.anim_speed = 0.16f;
  }
}

static void drawCreature(const FishData &f) {
  int cx = (int)f.x;
  int cy = (int)f.y;
  int dir = f.facing_right ? 1 : -1;

  if (f.species == SPECIES_FISH) {
    uint16_t mainCol = tft.color565(255, 123, 0);
    uint16_t accCol  = tft.color565(255, 185, 0);
    int rx = f.base_w / 2;
    int ry = f.base_h / 2;
    int wag = (int)(sin(f.anim_tick) * (ry * 0.45f));

    // Tail fin
    int tailBaseX = cx - dir * (rx - 2);
    int tailTipX  = cx - dir * (rx + (f.base_w / 3));
    fishSpr.fillTriangle(tailBaseX, cy, tailTipX, cy - ry + wag, tailTipX, cy + ry + wag, accCol);

    // Top & bottom fins
    fishSpr.fillEllipse(cx - dir * 2, cy - ry, rx / 2, ry / 3, accCol);
    fishSpr.fillEllipse(cx - dir * 2, cy + ry, rx / 3, ry / 4, accCol);

    // Body
    fishSpr.fillEllipse(cx, cy, rx, ry, mainCol);

    // Eye
    int eyeX = cx + dir * (rx / 2);
    int eyeY = cy - (ry / 4);
    fishSpr.fillCircle(eyeX, eyeY, max(2, f.base_h / 6), TFT_WHITE);
    fishSpr.fillCircle(eyeX + dir, eyeY, max(1, f.base_h / 12), TFT_BLACK);
  }
  else if (f.species == SPECIES_JELLYFISH) {
    uint16_t bellCol = tft.color565(255, 105, 255);
    uint16_t tentCol = tft.color565(200, 100, 230);
    int pulse = (int)(sin(f.anim_tick) * 3.0f);
    int rx = (f.base_w / 2) + pulse;
    int ry = (f.base_h / 3) - (pulse / 2);

    // Tentacles
    for (int i = -1; i <= 1; i++) {
      int tx = cx + i * (f.base_w / 4);
      int wave = (int)(sin(f.anim_tick + i) * 3.0f);
      fishSpr.drawLine(tx, cy, tx + wave, cy + (f.base_h / 2), tentCol);
      fishSpr.drawLine(tx + 1, cy, tx + wave + 1, cy + (f.base_h / 2), tentCol);
    }

    // Bell
    fishSpr.fillEllipse(cx, cy, rx, ry, bellCol);
  }
  else if (f.species == SPECIES_SEAHORSE) {
    uint16_t bodyCol = tft.color565(0, 235, 130);
    int bobY = cy + (int)(sin(f.anim_tick) * 4.0f);
    int headY = bobY - (f.base_h / 4);

    // Fluttering back fin
    int finW = 4 + (int)abs(sin(f.anim_tick * 1.5f) * 4.0f);
    fishSpr.fillRoundRect(cx - dir * (f.base_w / 2), bobY - 4, finW, 12, 2, tft.color565(120, 255, 190));

    // Torso, head, snout, curled tail
    fishSpr.fillEllipse(cx, bobY + 2, f.base_w / 3, f.base_h / 4, bodyCol);
    fishSpr.fillCircle(cx, headY, f.base_w / 3, bodyCol);
    fishSpr.fillRoundRect(dir > 0 ? cx : cx - 12, headY - 2, 12, 5, 2, bodyCol);
    fishSpr.fillCircle(cx - dir * 3, bobY + (f.base_h / 3), f.base_w / 5, bodyCol);

    // Eye
    fishSpr.fillCircle(cx + dir * 2, headY - 1, 2, TFT_WHITE);
    fishSpr.drawPixel(cx + dir * 3, headY - 1, TFT_BLACK);
  }
}

static void updateAndDrawBubbles(uint32_t t) {
  uint16_t bubCol = tft.color565(190, 240, 255);
  for (int i = 0; i < 6; i++) {
    bubbles[i].y -= bubbles[i].speed;
    if (bubbles[i].y < -10) {
      bubbles[i].y = 225 + (rand() % 20);
      bubbles[i].x = 20 + (rand() % 280);
    }
    int drawX = (int)(bubbles[i].x + sin((t * 0.003f) + bubbles[i].phase) * 4.0f);
    fishSpr.drawCircle(drawX, (int)bubbles[i].y, bubbles[i].r, bubCol);
  }
}

// ==========================================
// TOP-RIGHT TIE STATUS BADGES & HOME BUTTON
// ==========================================
static void drawTieBadge(int rightX, int y, int count, uint16_t bgCol, uint16_t txtCol, int &outWidth)
{
  String txt = String(count);
  int w = max(24, (int)txt.length() * 8 + 12);
  int x = rightX - w;

  fishSpr.fillRoundRect(x, y, w, 18, 9, bgCol);
  fishSpr.setTextColor(txtCol, bgCol);
  fishSpr.setTextDatum(MC_DATUM);
  fishSpr.drawString(txt, x + (w / 2), y + 9, 1);

  outWidth = w;
}

static void drawFishOverlay()
{
  // --- Epic Radar TIE Viewer Palette ---
  uint16_t greenCol  = tft.color565(0, 200, 81);    // #00C851 - OK / CONNECTED / ACTIVE (1)
  uint16_t redCol    = tft.color565(255, 68, 68);   // #ff4444 - ERROR / DISCONNECTED (0)
  uint16_t purpleCol = tft.color565(153, 0, 204);   // #9900cc - QUEUEING / RETRY (2)
  uint16_t grayCol   = tft.color565(158, 158, 158); // #9e9e9e - INACTIVE / DISABLED (3)
  uint16_t yellowCol = tft.color565(255, 255, 0);   // #ffff00 - OTHER / UNKNOWN (4)
  uint16_t cyanCol   = tft.color565(0, 180, 216);   // #00B4D8 - IGNORED / SNOOZED (5)
  uint16_t btnBg     = tft.color565(30, 35, 42);

  // --- Home Button (Top-Right) ---
  fishSpr.fillRoundRect(268, 4, 48, 18, 6, btnBg);
  fishSpr.drawRoundRect(268, 4, 48, 18, 6, tft.color565(80, 90, 105));
  fishSpr.setTextColor(TFT_WHITE, btnBg);
  fishSpr.setTextDatum(MC_DATUM);
  fishSpr.drawString("HOME", 292, 13, 1);

  // --- Tally Component Statuses (excluding snoozed items from active alerts) ---
  int totalErr = 0, totalQueue = 0, totalInact = 0, totalOk = 0, totalOther = 0, totalIgnored = 0;
  uint32_t now = millis();

  for (auto &inst : monitorInstances)
  {
    for (auto &comp : inst.components)
    {
      bool isIgnored = (comp.ignoreUntil != 0) &&
                       (comp.status == comp.ignoredStatus) &&
                       (comp.ignoreUntil == 0xFFFFFFFFUL || (int32_t)(now - comp.ignoreUntil) < 0);

      if (isIgnored)             totalIgnored++;
      else if (comp.status == 1) totalOk++;
      else if (comp.status == 0) totalErr++;
      else if (comp.status == 2) totalQueue++;
      else if (comp.status == 3) totalInact++;
      else                       totalOther++;
    }
  }

  // --- Draw Active Status Pills Right-to-Left (Left of HOME) ---
  int cursorX = 262;
  int badgeW = 0;

  if (totalOk > 0) {
    drawTieBadge(cursorX, 4, totalOk, greenCol, TFT_BLACK, badgeW);
    cursorX -= (badgeW + 4);
  }
  if (totalInact > 0) {
    drawTieBadge(cursorX, 4, totalInact, grayCol, TFT_BLACK, badgeW);
    cursorX -= (badgeW + 4);
  }
  if (totalIgnored > 0) {
    drawTieBadge(cursorX, 4, totalIgnored, cyanCol, TFT_BLACK, badgeW);
    cursorX -= (badgeW + 4);
  }
  if (totalOther > 0) {
    drawTieBadge(cursorX, 4, totalOther, yellowCol, TFT_BLACK, badgeW);
    cursorX -= (badgeW + 4);
  }
  if (totalQueue > 0) {
    drawTieBadge(cursorX, 4, totalQueue, purpleCol, TFT_WHITE, badgeW);
    cursorX -= (badgeW + 4);
  }
  if (totalErr > 0) {
    drawTieBadge(cursorX, 4, totalErr, redCol, TFT_WHITE, badgeW);
  }
}

// ==========================================
// PUBLIC APP LIFECYCLE
// ==========================================
void init_fish_app(String currentDateString) {
  deinit_fish_app();
  process_fish_feeding(currentDateString);

  fishSpr.setColorDepth(8);
  fish_sprite_ready = (fishSpr.createSprite(320, 240) != nullptr);

  for (int i = 0; i < 6; i++) {
    bubbles[i].x = 20 + (rand() % 280);
    bubbles[i].y = rand() % 240;
    bubbles[i].r = 2 + (rand() % 4);
    bubbles[i].speed = 0.6f + ((rand() % 10) * 0.1f);
    bubbles[i].phase = (rand() % 628) / 100.0f;
  }

  int parent_scale = (fish_zoom * 100) / 256;
  initCreature(0, true, parent_scale, SPECIES_FISH);
  initCreature(1, false, 100, SPECIES_JELLYFISH);
  initCreature(2, false, 100, SPECIES_SEAHORSE);
  for (int i = 3; i < fish_count && i < 11; i++) {
    initCreature(i, false, 75, (Species)(i % 3));
  }

  clock_initialized = true;
}

void run_fish_app() {
  if (!fish_sprite_ready) return;

  // Handle Top-Right Touches (HOME & TIE Status shortcut)
  int16_t tx, ty;
  if (get_mapped_touch(tx, ty))
  {
    if (ty <= 28)
    {
      if (tx >= 265)
      {
        // Top-right HOME button
        deinit_fish_app();
        fishtank_initialized = false;
        currentApp = APP_HOME;
        delay(200);
        return;
      }
      else if (tx >= 110)
      {
        // TIE status badges -> Unified System Summary / Monitor
        deinit_fish_app();
        fishtank_initialized = false;
        currentApp = APP_SYSTEM_STATS;
        delay(200);
        return;
      }
    }
  }

  uint32_t now = millis();
  if (now - last_fish_frame < 33) return; // ~30 FPS cap
  last_fish_frame = now;

  // 1. Background & Clock
  drawAquariumBackground(now);
  drawAquariumClock();

  // 2. Bubbles
  updateAndDrawBubbles(now);

  // 3. Update & Draw Creatures
  for (int i = 0; i < fish_count && i < 11; i++) {
    FishData &f = fishes[i];
    float dx = f.tx - f.x;
    float dy = f.ty - f.y;
    float dist = sqrt(dx * dx + dy * dy);

    if (dist < 6.0f) {
      if (f.species == SPECIES_JELLYFISH) {
        f.tx = constrain(f.x + ((rand() % 50) - 25), 30.0f, 290.0f);
        f.ty = 40 + (rand() % 140);
      } else {
        f.tx = 30 + (rand() % 260);
        f.ty = constrain(f.y + ((rand() % 50) - 25), 35.0f, 185.0f);
      }
      f.facing_right = (f.tx >= f.x);
    } else {
      f.x += (dx / dist) * f.speed;
      f.y += (dy / dist) * f.speed;
    }

    f.anim_tick += f.anim_speed;
    drawCreature(f);
  }

  // 4. Top-Right TIE Status Badges & HOME Button
  drawFishOverlay();

  fishSpr.pushSprite(0, 0);
}

void trigger_eating() { /* Optional expansion */ }
void stop_eating() { /* Optional expansion */ }

#endif