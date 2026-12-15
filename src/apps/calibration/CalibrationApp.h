#ifndef CALIBRATION_APP_H
#define CALIBRATION_APP_H

#include <TFT_eSPI.h>
#include <Preferences.h>
#include "Config.h"

extern TFT_eSPI tft;
extern Preferences preferences;
extern AppState currentApp;
extern int live_calData[4];

static bool calibrationScreenLoaded = false;
static int calStep = 0; // 0 = Top-Left, 1 = Bottom-Right

void draw_cal_icon(int cx, int cy, uint16_t col, uint16_t bg) {
    tft.drawCircle(cx, cy, 5, col);
    tft.drawLine(cx - 8, cy, cx + 8, cy, col);
    tft.drawLine(cx, cy - 8, cx, cy + 8, col);
}

static void drawCalCrosshair(int x, int y, const char *prompt) {
  tft.fillScreen(TFT_BLACK);
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.setTextDatum(MC_DATUM);
  tft.drawString("TOUCH CALIBRATION", 160, 100, 2);
  tft.setTextColor(TFT_CYAN, TFT_BLACK);
  tft.drawString(prompt, 160, 130, 2);

  tft.drawLine(x - 10, y, x + 10, y, TFT_RED);
  tft.drawLine(x, y - 10, x, y + 10, TFT_RED);
  tft.drawCircle(x, y, 6, TFT_WHITE);
}

void run_calibration_app() {
  if (!calibrationScreenLoaded) {
    calStep = 0;
    drawCalCrosshair(15, 15, "Tap TOP-LEFT crosshair");
    calibrationScreenLoaded = true;
  }

  uint16_t dummyX, dummyY;
  if (!tft.getTouch(&dummyX, &dummyY)) return;

  // Read raw coordinates and apply the same X/Y swap used in get_mapped_touch()
  uint16_t rawX, rawY;
  tft.getTouchRaw(&rawX, &rawY);
  uint16_t swappedX = rawY;
  uint16_t swappedY = rawX;

  // Wait for finger release so one tap doesn't trigger both steps
  while (tft.getTouch(&dummyX, &dummyY)) {
    delay(20);
  }
  delay(150);

  if (calStep == 0) {
    // Top-Left maps to outX = 0 (live_calData[1]) and outY = 0 (live_calData[2])
    live_calData[1] = swappedX;
    live_calData[2] = swappedY;
    calStep = 1;
    drawCalCrosshair(305, 225, "Tap BOTTOM-RIGHT crosshair");
  } else {
    // Bottom-Right maps to outX = 320 (live_calData[0]) and outY = 240 (live_calData[3])
    live_calData[0] = swappedX;
    live_calData[3] = swappedY;

    preferences.begin("rainbow", false);
    preferences.putBool("is_cal", true);
    preferences.putInt("cal_x0", live_calData[0]);
    preferences.putInt("cal_x1", live_calData[1]);
    preferences.putInt("cal_y0", live_calData[2]);
    preferences.putInt("cal_y1", live_calData[3]);
    preferences.end();

    tft.fillScreen(TFT_BLACK);
    tft.setTextColor(TFT_GREEN, TFT_BLACK);
    tft.setTextDatum(MC_DATUM);
    tft.drawString("Calibration Saved!", 160, 120, 2);
    delay(800);

    calibrationScreenLoaded = false;
    calStep = 0;
    currentApp = APP_HOME;
  }
}

#endif