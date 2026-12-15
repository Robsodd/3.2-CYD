#ifndef HOME_APP_H
#define HOME_APP_H

#include <Arduino.h>
#include <TFT_eSPI.h>
#include <Preferences.h>
#include "Config.h"
#include "HeaderBar.h"

// --- External OS Variables ---
extern TFT_eSPI tft;
extern Preferences preferences;
extern AppState currentApp;
extern bool get_mapped_touch(int16_t &outX, int16_t &outY);

// AppItem is defined in main.cpp — make sure HomeApp.h is included AFTER myApps[]
// or move struct AppItem into Config.h
extern AppItem myApps[];
extern const int numApps;

static bool homeScreenLoaded = false;
static bool inHomeSettings = false;

// Accent colors for each tile
static uint16_t getAppAccent(AppState id)
{
    switch (id)
    {
    case APP_FISH_TANK:       return tft.color565(0, 190, 255);   // Ocean Cyan
    case APP_LED_CONTROLLER:  return tft.color565(200, 80, 255);  // Purple
    case APP_WEATHER:         return tft.color565(255, 200, 40);  // Sun Amber
    case APP_FOOTBALL:        return tft.color565(45, 210, 115);  // Pitch Green
    case APP_SYSTEM_STATS:    return tft.color565(255, 95, 95);   // Alert Red
    case APP_SUMMARY_MONITOR: return tft.color565(80, 160, 255);  // Steel Blue
    case APP_CALIBRATION:     return tft.color565(160, 165, 175); // Slate Grey
    case APP_RADIO:           return tft.color565(255, 130, 50);  // Radio Orange
    case APP_HEADER_SETTINGS: return tft.color565(0, 200, 180);   // Teal
    default:                  return tft.color565(120, 120, 120);
    }
}

static void draw_home_screen()
{
    uint16_t bgCol     = tft.color565(18, 18, 18);
    uint16_t cardBg    = tft.color565(30, 32, 36);
    uint16_t borderCol = tft.color565(48, 52, 58);
    uint16_t onCol     = tft.color565(45, 210, 115);
    uint16_t offCol    = tft.color565(70, 74, 82);

    tft.fillScreen(bgCol);

    if (inHomeSettings) {
        drawGlobalHeader("TOGGLE APPS", "DONE", tft.color565(45, 160, 90));
    } else {
        drawGlobalHeader("", "CFG");
    }

    // 2 columns x 4 rows grid
    const int cardW = 145;
    const int cardH = 42;
    const int startX[2] = {10, 165};
    const int startY = 44;
    const int rowStep = 48;

    int slot = 0;
    for (int i = 0; i < numApps && slot < 8; i++)
    {
        // In normal mode, skip disabled apps; in settings mode, show all apps
        if (!inHomeSettings && !myApps[i].enabled) continue;

        int col = slot % 2;
        int row = slot / 2;
        int x = startX[col];
        int y = startY + (row * rowStep);

        tft.fillRoundRect(x, y, cardW, cardH, 8, cardBg);
        tft.drawRoundRect(x, y, cardW, cardH, 8, borderCol);

        if (inHomeSettings)
        {
            // Left status bar (Green = enabled, Grey = disabled)
            tft.fillRoundRect(x + 1, y + 1, 6, cardH - 2, 2, myApps[i].enabled ? onCol : offCol);

            tft.setTextColor(myApps[i].enabled ? TFT_WHITE : tft.color565(120, 125, 135), cardBg);
            tft.setTextDatum(ML_DATUM);
            tft.drawString(myApps[i].name, x + 14, y + (cardH / 2), 2);
        }
        else
        {
            // Left accent bar
            tft.fillRoundRect(x + 1, y + 1, 5, cardH - 2, 2, getAppAccent(myApps[i].id));

            tft.setTextColor(TFT_WHITE, cardBg);
            tft.setTextDatum(ML_DATUM);
            tft.drawString(myApps[i].name, x + 14, y + (cardH / 2), 2);
        }

        slot++;
    }
}

void run_home_app()
{
    if (!homeScreenLoaded)
    {
        draw_home_screen();
        homeScreenLoaded = true;
    }

    updateGlobalHeader();

    int16_t tx, ty;
    if (!get_mapped_touch(tx, ty)) return;

    // 1. Shared Header Touches (CFG/DONE button, BLE pill, TIE alert badge)
    HeaderTouchResult hdrRes = handleGlobalHeaderTouch(tx, ty);
    if (hdrRes == HDR_TOUCH_RIGHT_BTN)
    {
        inHomeSettings = !inHomeSettings;
        draw_home_screen();
        delay(200);
        return;
    }
    if (hdrRes == HDR_TOUCH_HANDLED)
    {
        // If tapping the TIE badge switched us away from Home, force redraw on return
        if (currentApp != APP_HOME) {
            homeScreenLoaded = false;
        }
        return;
    }

    // 2. Grid Tile Taps (y >= 42)
    if (ty >= 42)
    {
        int col = (tx < 160) ? 0 : 1;
        int row = (ty - 44) / 48;
        if (row < 0 || row > 3) return;

        int tappedSlot = (row * 2) + col;

        // Map the tapped grid slot back to the matching myApps[] index
        int slot = 0;
        for (int i = 0; i < numApps; i++)
        {
            if (!inHomeSettings && !myApps[i].enabled) continue;

            if (slot == tappedSlot)
            {
                if (inHomeSettings)
                {
                    myApps[i].enabled = !myApps[i].enabled;
                    preferences.begin("rainbow", false);
                    preferences.putBool(myApps[i].prefKey, myApps[i].enabled);
                    preferences.end();
                    draw_home_screen();
                }
                else
                {
                    homeScreenLoaded = false;
                    currentApp = myApps[i].id;
                }
                delay(200);
                return;
            }
            slot++;
        }
    }
}

#endif
