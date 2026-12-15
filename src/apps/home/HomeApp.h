#ifndef HOME_APP_H
#define HOME_APP_H

#include <Arduino.h>
#include <TFT_eSPI.h>
#include <Preferences.h>
#include "Config.h"
#include "HeaderBar.h"

extern TFT_eSPI tft;
extern Preferences preferences;
extern AppState currentApp;
extern bool get_mapped_touch(int16_t &outX, int16_t &outY);

bool homeScreenLoaded = false;
static bool inHomeSettings = false;

// --- Per-App Accent Colors ---
static uint16_t getAppAccent(AppState id)
{
    switch (id)
    {
        case APP_FISH_TANK:         return tft.color565(0, 185, 255);   // Aqua Blue
        case APP_LED_CONTROLLER:    return tft.color565(180, 80, 255);  // Purple
        case APP_WEATHER:           return tft.color565(255, 195, 40);  // Amber
        case APP_FOOTBALL:          return tft.color565(45, 210, 115);  // Pitch Green
        case APP_SYSTEM_STATS:      return tft.color565(255, 75, 75);   // Alert Red
        case APP_CALIBRATION:       return tft.color565(150, 160, 175); // Slate
        case APP_RADIO:             return tft.color565(0, 220, 180);   // Teal
        case APP_HEADER_SETTINGS:   return tft.color565(80, 170, 255);  // Sky Blue
        case APP_CAROUSEL_SETTINGS: return tft.color565(255, 110, 180); // Pink
        default:                    return TFT_CYAN;
    }
}

static int countVisibleHomeApps()
{
    int count = 0;
    for (int i = 0; i < numApps; i++) {
        if (inHomeSettings || myApps[i].enabled) count++;
    }
    return count;
}

static void getHomeGridMetrics(int visibleCount, int &startY, int &cardH, int &rowStep, int &maxRows)
{
    if (visibleCount > 8) {
        startY  = 41;
        cardH   = 35;
        rowStep = 39;
        maxRows = 5; // 2x5 grid (up to 10 apps)
    } else {
        startY  = 44;
        cardH   = 42;
        rowStep = 48;
        maxRows = 4; // 2x4 grid (up to 8 apps)
    }
}

// --- Draw Home Grid (Normal & Settings Modes) ---
static void draw_home_screen()
{
    uint16_t bgCol     = tft.color565(18, 18, 18);
    uint16_t cardBg    = tft.color565(30, 32, 36);
    uint16_t borderCol = tft.color565(48, 52, 58);
    uint16_t onCol     = tft.color565(45, 210, 115);
    uint16_t offCol    = tft.color565(75, 80, 90);

    tft.fillScreen(bgCol);

    if (inHomeSettings) {
        drawGlobalHeader("TOGGLE APPS", "DONE", tft.color565(45, 160, 90));
    } else {
        drawGlobalHeader("", "GEAR");
    }

    const int startX[2] = {10, 164};
    const int cardW     = 146;
    int startY, cardH, rowStep, maxRows;
    getHomeGridMetrics(countVisibleHomeApps(), startY, cardH, rowStep, maxRows);
    int maxSlots = maxRows * 2;

    int slot = 0;
    for (int i = 0; i < numApps && slot < maxSlots; i++)
    {
        if (!inHomeSettings && !myApps[i].enabled) continue;

        int col = slot % 2;
        int row = slot / 2;
        int x = startX[col];
        int y = startY + (row * rowStep);

        tft.fillRoundRect(x, y, cardW, cardH, 8, cardBg);
        tft.drawRoundRect(x, y, cardW, cardH, 8, borderCol);

        uint16_t accentCol = inHomeSettings
            ? (myApps[i].enabled ? onCol : offCol)
            : getAppAccent(myApps[i].id);

        // Left status / accent bar
        tft.fillRoundRect(x + 1, y + 1, inHomeSettings ? 6 : 5, cardH - 2, 2, accentCol);

        // App icon (if defined)
        int textX = x + 14;
        if (myApps[i].drawIcon != nullptr)
        {
            myApps[i].drawIcon(x + 19, y + (cardH / 2), accentCol, cardBg);
            textX = x + 33;
        }

        // App label
        uint16_t textCol = (inHomeSettings && !myApps[i].enabled)
            ? tft.color565(120, 125, 135)
            : TFT_WHITE;

        tft.setTextColor(textCol, cardBg);
        tft.setTextDatum(ML_DATUM);
        tft.drawString(myApps[i].name, textX, y + (cardH / 2), 2);

        slot++;
    }
}

// --- Main Home Loop ---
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

    // 1. Shared Header Touches (GEAR/DONE, Carousel, BLE pill, TIE status pills)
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
        if (currentApp != APP_HOME)
        {
            inHomeSettings = false;
            homeScreenLoaded = false;
        }
        return;
    }

    // 2. App Grid Touch (2x4 or 2x5 depending on visible count)
    int startY, cardH, rowStep, maxRows;
    getHomeGridMetrics(countVisibleHomeApps(), startY, cardH, rowStep, maxRows);
    int maxSlots = maxRows * 2;

    if (ty >= startY && ty < startY + (maxRows * rowStep))
    {
        int col = (tx < 160) ? 0 : 1;
        int row = (ty - startY) / rowStep;
        int tappedSlot = (row * 2) + col;

        int slot = 0;
        for (int i = 0; i < numApps && slot < maxSlots; i++)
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
                    delay(200);
                }
                else
                {
                    homeScreenLoaded = false;
                    currentApp = myApps[i].id;
                    delay(200);
                }
                return;
            }
            slot++;
        }
    }
}

#endif