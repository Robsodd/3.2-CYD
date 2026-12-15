#ifndef HOME_APP_H
#define HOME_APP_H

#include <Arduino.h>
#include <TFT_eSPI.h>
#include <Preferences.h>
#include <WiFi.h>
#include "Config.h"

// --- External OS Variables ---
extern TFT_eSPI tft;
extern Preferences preferences;
extern AppState currentApp;
extern String currentBrowserTime;
extern bool get_mapped_touch(int16_t &outX, int16_t &outY);
extern bool isBleConnected;
extern void restartBleAdvertising();

// AppItem is defined in main.cpp — make sure HomeApp.h is included AFTER myApps[]
// or move struct AppItem into Config.h
extern AppItem myApps[];
extern const int numApps;

static bool homeScreenLoaded = false;
static bool inHomeSettings = false;
static String lastHomeTime = "";
static bool lastWifiState = false;
static bool lastBleState = false;

// BLE Pill center coordinates in header
static const int BLE_ICON_CX = 214;
static const int BLE_ICON_CY = 18;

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
    default:                  return tft.color565(120, 120, 120);
    }
}

static void drawBleIcon(int cx, int cy, bool pulsing)
{
    uint16_t pillBg  = tft.color565(32, 36, 44);
    uint16_t iconCol = pulsing        ? tft.color565(255, 195, 40)  // Amber while restarting
                     : isBleConnected ? tft.color565(0, 175, 255)   // Blue when connected
                                      : tft.color565(110, 115, 125); // Gray when disconnected

    // Pill background (tap target: x = cx-18..cx+18, y = cy-11..cy+11)
    tft.fillRoundRect(cx - 18, cy - 11, 36, 22, 6, pillBg);
    tft.drawRoundRect(cx - 18, cy - 11, 36, 22, 6, isBleConnected ? iconCol : tft.color565(55, 60, 70));

    // Mini Bluetooth rune
    int rx = cx - 9;
    tft.drawLine(rx,     cy - 6, rx,     cy + 6, iconCol);
    tft.drawLine(rx,     cy - 6, rx + 4, cy - 3, iconCol);
    tft.drawLine(rx + 4, cy - 3, rx - 3, cy + 3, iconCol);
    tft.drawLine(rx,     cy + 6, rx + 4, cy + 3, iconCol);
    tft.drawLine(rx + 4, cy + 3, rx - 3, cy - 3, iconCol);

    // Status dot beside the rune
    tft.fillCircle(cx + 8, cy, 3, iconCol);
}

static void drawHomeHeader()
{
    uint16_t bgCol  = tft.color565(18, 18, 18);
    uint16_t btnCol = inHomeSettings ? tft.color565(45, 160, 90) : tft.color565(45, 48, 54);
    bool wifiOk     = (WiFi.status() == WL_CONNECTED);

    tft.fillRect(0, 0, 320, 36, bgCol);

    // Left: Clock
    tft.setTextColor(TFT_CYAN, bgCol);
    tft.setTextDatum(ML_DATUM);
    tft.drawString(currentBrowserTime, 10, 18, 2);

    // Center: Title or Wi-Fi + BLE indicators
    if (inHomeSettings)
    {
        tft.setTextDatum(MC_DATUM);
        tft.setTextColor(TFT_WHITE, bgCol);
        tft.drawString("TOGGLE APPS", 155, 18, 2);
    }
    else
    {
        // Wi-Fi Indicator
        tft.fillCircle(96, 18, 4, wifiOk ? tft.color565(45, 210, 115) : tft.color565(120, 120, 120));
        tft.setTextDatum(ML_DATUM);
        tft.setTextColor(wifiOk ? TFT_LIGHTGREY : tft.color565(120, 120, 120), bgCol);
        tft.drawString(wifiOk ? "WIFI" : "OFFLINE", 106, 18, 2);

        // BLE Indicator (tappable when disconnected)
        drawBleIcon(BLE_ICON_CX, BLE_ICON_CY, false);
    }

    // Right: CFG / DONE Button (x = 255..315, y = 4..32)
    tft.fillRoundRect(255, 4, 60, 28, 6, btnCol);
    tft.setTextDatum(MC_DATUM);
    tft.setTextColor(TFT_WHITE, btnCol);
    tft.drawString(inHomeSettings ? "DONE" : "CFG", 285, 18, 2);

    tft.drawLine(0, 36, 320, 36, tft.color565(55, 55, 55));

    lastHomeTime = currentBrowserTime;
    lastWifiState = wifiOk;
    lastBleState = isBleConnected;
}

static void draw_home_screen()
{
    uint16_t bgCol     = tft.color565(18, 18, 18);
    uint16_t cardBg    = tft.color565(30, 32, 36);
    uint16_t borderCol = tft.color565(48, 52, 58);
    uint16_t onCol     = tft.color565(45, 210, 115);
    uint16_t offCol    = tft.color565(70, 74, 82);

    tft.fillScreen(bgCol);
    drawHomeHeader();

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

    // Update header only if clock, Wi-Fi, or BLE state changed
    bool wifiNow = (WiFi.status() == WL_CONNECTED);
    if (currentBrowserTime != lastHomeTime || wifiNow != lastWifiState || isBleConnected != lastBleState)
    {
        drawHomeHeader();
    }

    int16_t tx, ty;
    if (!get_mapped_touch(tx, ty)) return;

    // 1. Top-Right CFG / DONE Button
    if (tx >= 250 && ty <= 38)
    {
        inHomeSettings = !inHomeSettings;
        draw_home_screen();
        delay(200);
        return;
    }

    // 2. BLE Icon Tap (Header, left of CFG button)
    if (!inHomeSettings && ty <= 38 && tx >= (BLE_ICON_CX - 22) && tx <= (BLE_ICON_CX + 22))
    {
        if (!isBleConnected)
        {
            drawBleIcon(BLE_ICON_CX, BLE_ICON_CY, true);   // Flash amber
            restartBleAdvertising();
            delay(250);
            drawBleIcon(BLE_ICON_CX, BLE_ICON_CY, false);  // Return to gray until connected
        }
        delay(200);
        return;
    }

    // 3. Grid Tile Taps (y >= 42)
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