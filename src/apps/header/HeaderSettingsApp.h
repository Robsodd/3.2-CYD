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

static void drawHeaderToggleRow(int idx, const char *label, bool enabled)
{
    uint16_t cardBg = tft.color565(30, 32, 36);
    uint16_t border = tft.color565(48, 52, 58);
    uint16_t onCol  = tft.color565(45, 210, 115);
    uint16_t offCol = tft.color565(75, 80, 90);

    int y = 44 + (idx * 38);
    int h = 32;

    tft.fillRoundRect(10, y, 300, h, 6, cardBg);
    tft.drawRoundRect(10, y, 300, h, 6, border);

    // Left accent bar
    tft.fillRoundRect(11, y + 1, 5, h - 2, 2, enabled ? onCol : offCol);

    // Label
    tft.setTextColor(enabled ? TFT_WHITE : tft.color565(135, 140, 150), cardBg);
    tft.setTextDatum(ML_DATUM);
    tft.drawString(label, 24, y + (h / 2), 2);

    // Right ON/OFF pill
    uint16_t pillCol = enabled ? onCol : offCol;
    tft.fillRoundRect(256, y + 5, 46, 22, 6, pillCol);
    tft.setTextColor(enabled ? TFT_BLACK : TFT_WHITE, pillCol);
    tft.setTextDatum(MC_DATUM);
    tft.drawString(enabled ? "ON" : "OFF", 279, y + (h / 2), 2);
}

static void draw_header_settings_screen()
{
    loadHeaderConfig();
    tft.fillScreen(tft.color565(18, 18, 18));

    // Live preview header (empty title so Clock toggle is visible)
    drawGlobalHeader("", "HOME");

    drawHeaderToggleRow(0, "Clock (Browser Time)", headerCfg.showClock);
    drawHeaderToggleRow(1, "Wi-Fi Signal Icon",    headerCfg.showWifi);
    drawHeaderToggleRow(2, "Bluetooth Status Pill", headerCfg.showBle);
    drawHeaderToggleRow(3, "TIE Alert Badge",      headerCfg.showTieBadge);
    drawHeaderToggleRow(4, "SD Card Indicator",    headerCfg.showSd);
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

    // Header touch (HOME or BLE/TIE icons)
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

    // 5 Toggle Rows (y = 44..234)
    if (ty >= 44 && ty < 234) {
        int row = (ty - 44) / 38;
        if (row < 0 || row > 4) return;

        switch (row) {
            case 0: headerCfg.showClock    = !headerCfg.showClock;    break;
            case 1: headerCfg.showWifi     = !headerCfg.showWifi;     break;
            case 2: headerCfg.showBle      = !headerCfg.showBle;      break;
            case 3: headerCfg.showTieBadge = !headerCfg.showTieBadge; break;
            case 4: headerCfg.showSd       = !headerCfg.showSd;       break;
        }

        saveHeaderConfig();

        // Redraw live header + the tapped row
        drawGlobalHeader("", "HOME");
        const char *labels[5] = {
            "Clock (Browser Time)",
            "Wi-Fi Signal Icon",
            "Bluetooth Status Pill",
            "TIE Alert Badge",
            "SD Card Indicator"
        };
        bool vals[5] = {
            headerCfg.showClock,
            headerCfg.showWifi,
            headerCfg.showBle,
            headerCfg.showTieBadge,
            headerCfg.showSd
        };
        drawHeaderToggleRow(row, labels[row], vals[row]);
        delay(200);
    }
}

#endif
