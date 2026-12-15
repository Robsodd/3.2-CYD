#ifndef HEADER_SETTINGS_APP_H
#define HEADER_SETTINGS_APP_H

#include <Arduino.h>
#include <TFT_eSPI.h>
#include "Config.h"
#include "HeaderBar.h"

extern TFT_eSPI tft;
extern AppState currentApp;
extern bool get_mapped_touch(int16_t &outX, int16_t &outY);

static bool hdrSettingsLoaded = false;

void reset_header_settings_screen()
{
    hdrSettingsLoaded = false;
}

void draw_header_icon(int cx, int cy, uint16_t col, uint16_t bg) {
    tft.drawRoundRect(cx - 8, cy - 6, 16, 12, 2, col);
    tft.fillRect(cx - 8, cy - 6, 16, 4, col); // Highlighted top bar
}

static bool *getHeaderFlagPtr(int idx)
{
    switch (idx) {
        case 0: return &headerCfg.showClock;
        case 1: return &headerCfg.showWifi;
        case 2: return &headerCfg.showBle;
        case 3: return &headerCfg.showSd;
        case 4: return &headerCfg.showErr;
        case 5: return &headerCfg.showQueue;
        case 6: return &headerCfg.showOther;
        case 7: return &headerCfg.showInact;
        case 8: return &headerCfg.showIgnored;
        case 9: return &headerCfg.showOk;
        default: return nullptr;
    }
}

static const char *getHeaderFlagLabel(int idx)
{
    static const char *labels[10] = {
        "Clock", "Wi-Fi", "Bluetooth", "SD Card",
        "Errors", "Queueing", "Other", "Inactive",
        "Ignored", "OK"
    };
    return (idx >= 0 && idx < 10) ? labels[idx] : "";
}

static uint16_t getHeaderFlagAccent(int idx)
{
    switch (idx) {
        case 0: return TFT_CYAN;                     // Clock
        case 1: return tft.color565(45, 210, 115);   // Wi-Fi
        case 2: return tft.color565(0, 175, 255);    // Bluetooth
        case 3: return tft.color565(80, 180, 255);   // SD Card
        case 4: return tft.color565(255, 68, 68);    // Errors
        case 5: return tft.color565(153, 0, 204);    // Queueing
        case 6: return tft.color565(255, 255, 0);    // Other
        case 7: return tft.color565(158, 158, 158);  // Inactive
        case 8: return tft.color565(0, 180, 216);    // Ignored
        case 9: return tft.color565(0, 200, 81);     // OK
        default: return TFT_WHITE;
    }
}

static void drawHeaderToggleTile(int idx)
{
    bool *flagPtr = getHeaderFlagPtr(idx);
    if (!flagPtr) return;
    bool enabled = *flagPtr;

    uint16_t cardBg = tft.color565(30, 32, 36);
    uint16_t border = tft.color565(48, 52, 58);
    uint16_t accent = getHeaderFlagAccent(idx);
    uint16_t offCol = tft.color565(75, 80, 90);

    int col = idx % 2;
    int row = idx / 2;
    int x = (col == 0) ? 10 : 164;
    int y = 44 + (row * 38);
    int w = 146;
    int h = 32;

    tft.fillRoundRect(x, y, w, h, 6, cardBg);
    tft.drawRoundRect(x, y, w, h, 6, enabled ? accent : border);
    tft.fillRoundRect(x + 1, y + 1, 5, h - 2, 2, enabled ? accent : offCol);

    tft.setTextColor(enabled ? TFT_WHITE : tft.color565(130, 135, 145), cardBg);
    tft.setTextDatum(ML_DATUM);
    tft.drawString(getHeaderFlagLabel(idx), x + 13, y + (h / 2), 2);

    // Compact ON/OFF pill on right
    uint16_t pillCol = enabled ? accent : offCol;
    uint16_t txtCol  = (enabled && (idx == 0 || idx == 1 || idx == 6 || idx == 7 || idx == 8 || idx == 9)) ? TFT_BLACK : TFT_WHITE;
    tft.fillRoundRect(x + w - 38, y + 6, 32, 20, 5, pillCol);
    tft.setTextColor(txtCol, pillCol);
    tft.setTextDatum(MC_DATUM);
    tft.drawString(enabled ? "ON" : "OFF", x + w - 22, y + (h / 2), 1);
}

static void draw_header_settings_screen()
{
    loadHeaderConfig();
    tft.fillScreen(tft.color565(18, 18, 18));

    // Live preview header at top
    drawGlobalHeader("", "HOME");

    for (int i = 0; i < 10; i++) {
        drawHeaderToggleTile(i);
    }
}

void run_header_settings_app()
{
    if (!hdrSettingsLoaded) {
        draw_header_settings_screen();
        hdrSettingsLoaded = true;
    }

    updateGlobalHeader();

    int16_t tx, ty;
    if (!get_mapped_touch(tx, ty)) return;

    HeaderTouchResult hdrRes = handleGlobalHeaderTouch(tx, ty);
    if (hdrRes == HDR_TOUCH_RIGHT_BTN) {
        hdrSettingsLoaded = false;
        currentApp = APP_HOME;
        delay(200);
        return;
    }
    if (hdrRes == HDR_TOUCH_HANDLED) {
        if (currentApp != APP_HEADER_SETTINGS) {
            hdrSettingsLoaded = false;
        }
        return;
    }

    // 2x5 Grid Touch (y = 44..234)
    if (ty >= 44 && ty < 234) {
        int col = (tx < 160) ? 0 : 1;
        int row = (ty - 44) / 38;
        int idx = (row * 2) + col;

        bool *flagPtr = getHeaderFlagPtr(idx);
        if (flagPtr) {
            *flagPtr = !(*flagPtr);
            saveHeaderConfig();
            drawGlobalHeader("", "HOME");
            drawHeaderToggleTile(idx);
            delay(200);
        }
    }
}

#endif