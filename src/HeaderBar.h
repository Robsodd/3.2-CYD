#ifndef HEADER_BAR_H
#define HEADER_BAR_H

#include <Arduino.h>
#include <TFT_eSPI.h>
#include <Preferences.h>
#include <WiFi.h>
#include <vector>
#include "Config.h"

// --- External OS Variables ---
extern TFT_eSPI tft;
extern Preferences preferences;
extern AppState currentApp;
extern String currentBrowserTime;
extern bool isBleConnected;
extern void restartBleAdvertising();
extern bool isSDReady();
extern std::vector<IrisInstance> monitorInstances;

// --- Persistent Header Configuration ---
struct HeaderConfig {
    bool showClock    = true;
    bool showWifi     = true;
    bool showBle      = true;
    bool showTieBadge = true;
    bool showSd       = true;
};

HeaderConfig headerCfg;
static bool headerCfgLoaded = false;

// --- Touch Result for Calling Apps ---
enum HeaderTouchResult {
    HDR_TOUCH_NONE = 0,
    HDR_TOUCH_HANDLED,   // Handled internally (BLE tap or TIE badge jump)
    HDR_TOUCH_RIGHT_BTN  // Right button tapped (HOME / CFG / DONE / BACK)
};

// --- Internal State & Dynamic Hitboxes ---
static String hdrActiveTitle = "";
static String hdrActiveRightBtn = "HOME";
static uint16_t hdrActiveRightBtnCol = 0;

static int hdrBleX1 = -1, hdrBleX2 = -1;
static int hdrTieX1 = -1, hdrTieX2 = -1;

static String hdrLastTime = "";
static bool hdrLastWifi = false;
static bool hdrLastBle  = false;
static bool hdrLastSd   = false;
static int hdrLastTieCode  = -1;
static int hdrLastTieCount = -1;

// --- Load / Save Preferences ---
void loadHeaderConfig()
{
    if (headerCfgLoaded) return;
    preferences.begin("rainbow", true);
    headerCfg.showClock    = preferences.getBool("hdr_clk",  true);
    headerCfg.showWifi     = preferences.getBool("hdr_wifi", true);
    headerCfg.showBle      = preferences.getBool("hdr_ble",  true);
    headerCfg.showTieBadge = preferences.getBool("hdr_tie",  true);
    headerCfg.showSd       = preferences.getBool("hdr_sd",   true);
    preferences.end();
    headerCfgLoaded = true;
}

void saveHeaderConfig()
{
    preferences.begin("rainbow", false);
    preferences.putBool("hdr_clk",  headerCfg.showClock);
    preferences.putBool("hdr_wifi", headerCfg.showWifi);
    preferences.putBool("hdr_ble",  headerCfg.showBle);
    preferences.putBool("hdr_tie",  headerCfg.showTieBadge);
    preferences.putBool("hdr_sd",   headerCfg.showSd);
    preferences.end();
}

// --- Mini Icon Renderers ---
static void hdrDrawBlePill(int cx, int cy, bool pulsing)
{
    uint16_t pillBg  = tft.color565(32, 36, 44);
    uint16_t iconCol = pulsing        ? tft.color565(255, 195, 40)  // Amber while restarting
                     : isBleConnected ? tft.color565(0, 175, 255)   // Blue when connected
                                      : tft.color565(110, 115, 125); // Gray when disconnected

    tft.fillRoundRect(cx - 18, cy - 11, 36, 22, 6, pillBg);
    tft.drawRoundRect(cx - 18, cy - 11, 36, 22, 6, isBleConnected ? iconCol : tft.color565(55, 60, 70));

    int rx = cx - 9;
    tft.drawLine(rx,     cy - 6, rx,     cy + 6, iconCol);
    tft.drawLine(rx,     cy - 6, rx + 4, cy - 3, iconCol);
    tft.drawLine(rx + 4, cy - 3, rx - 3, cy + 3, iconCol);
    tft.drawLine(rx,     cy + 6, rx + 4, cy + 3, iconCol);
    tft.drawLine(rx + 4, cy + 3, rx - 3, cy - 3, iconCol);

    tft.fillCircle(cx + 8, cy, 3, iconCol);
}

static void hdrDrawWifiIcon(int rightX, int cy, bool connected)
{
    uint16_t col = connected ? tft.color565(45, 210, 115) : tft.color565(90, 95, 105);
    int x = rightX - 15;
    // 3-bar signal strength icon
    tft.fillRect(x,      cy + 2, 3, 5,  col);
    tft.fillRect(x + 5,  cy - 2, 3, 9,  col);
    tft.fillRect(x + 10, cy - 6, 3, 13, col);
}

static void hdrDrawSdIcon(int rightX, int cy, bool mounted)
{
    uint16_t col = mounted ? tft.color565(80, 180, 255) : tft.color565(80, 84, 92);
    int x = rightX - 13;
    int y = cy - 7;
    // Compact microSD outline
    tft.drawRect(x, y, 12, 14, col);
    tft.fillRect(x + 2, y + 2, 2, 4, col);
    tft.fillRect(x + 5, y + 2, 2, 4, col);
    tft.fillRect(x + 8, y + 2, 2, 4, col);
}

static void hdrGetTieSummary(int &outCode, int &outCount)
{
    int err = 0, queue = 0, other = 0, ok = 0;
    uint32_t now = millis();

    for (const auto &inst : monitorInstances) {
        for (const auto &comp : inst.components) {
            bool isIgnored = (comp.ignoreUntil != 0) &&
                             (comp.status == comp.ignoredStatus) &&
                             (comp.ignoreUntil == 0xFFFFFFFFUL || (int32_t)(now - comp.ignoreUntil) < 0);
            if (isIgnored) continue;

            if (comp.status == 0)      err++;
            else if (comp.status == 2) queue++;
            else if (comp.status == 1) ok++;
            else if (comp.status != 3) other++;
        }
    }

    if (err > 0)        { outCode = 0; outCount = err; }
    else if (queue > 0) { outCode = 2; outCount = queue; }
    else if (other > 0) { outCode = 4; outCount = other; }
    else if (ok > 0)    { outCode = 1; outCount = ok; }
    else                { outCode = -1; outCount = 0; }
}

// --- Main Draw Function ---
// Pass leftTitle = "" to show the clock on the left (when showClock is enabled).
// Pass rightBtnLabel = "" to hide the right button.
void drawGlobalHeader(const char *leftTitle = "", const char *rightBtnLabel = "HOME", uint16_t rightBtnCol = 0)
{
    loadHeaderConfig();

    hdrActiveTitle = String(leftTitle);
    hdrActiveRightBtn = String(rightBtnLabel);
    hdrActiveRightBtnCol = (rightBtnCol == 0) ? tft.color565(45, 48, 54) : rightBtnCol;

    uint16_t bgCol = tft.color565(18, 18, 18);
    bool wifiOk    = (WiFi.status() == WL_CONNECTED);
    bool sdOk      = isSDReady();
    int tieCode = -1, tieCount = 0;
    hdrGetTieSummary(tieCode, tieCount);

    tft.fillRect(0, 0, 320, 36, bgCol);

    // 1. Left: Page Title OR Clock
    tft.setTextDatum(ML_DATUM);
    if (hdrActiveTitle.length() > 0) {
        tft.setTextColor(TFT_WHITE, bgCol);
        tft.drawString(hdrActiveTitle, 10, 18, 2);
    } else if (headerCfg.showClock) {
        tft.setTextColor(TFT_CYAN, bgCol);
        tft.drawString(currentBrowserTime, 10, 18, 2);
    }

    // 2. Right Button (x = 255..315)
    int cursorX = 312;
    if (hdrActiveRightBtn.length() > 0) {
        tft.fillRoundRect(255, 4, 60, 28, 6, hdrActiveRightBtnCol);
        tft.setTextColor(TFT_WHITE, hdrActiveRightBtnCol);
        tft.setTextDatum(MC_DATUM);
        tft.drawString(hdrActiveRightBtn, 285, 18, 2);
        cursorX = 248;
    }

    // Reset dynamic hitboxes
    hdrBleX1 = hdrBleX2 = -1;
    hdrTieX1 = hdrTieX2 = -1;

    // 3. Dynamic Icon Tray (packed right-to-left)
    if (headerCfg.showBle) {
        int cx = cursorX - 18;
        hdrDrawBlePill(cx, 18, false);
        hdrBleX1 = cx - 20;
        hdrBleX2 = cx + 20;
        cursorX -= 42;
    }

    if (headerCfg.showWifi) {
        hdrDrawWifiIcon(cursorX, 18, wifiOk);
        cursorX -= 22;
    }

    if (headerCfg.showSd) {
        hdrDrawSdIcon(cursorX, 18, sdOk);
        cursorX -= 20;
    }

    if (headerCfg.showTieBadge && tieCode != -1) {
        uint16_t badgeCol = tft.color565(0, 200, 81);   // OK Green
        uint16_t txtCol   = TFT_BLACK;
        if (tieCode == 0)      { badgeCol = tft.color565(255, 68, 68);  txtCol = TFT_WHITE; } // ERR
        else if (tieCode == 2) { badgeCol = tft.color565(153, 0, 204);  txtCol = TFT_WHITE; } // QUEUE
        else if (tieCode == 4) { badgeCol = tft.color565(255, 255, 0);  txtCol = TFT_BLACK; } // OTHER

        String numStr = (tieCount > 99) ? "99+" : String(tieCount);
        int pillW = max(22, (int)(numStr.length() * 8) + 10);
        int px = cursorX - pillW;

        tft.fillRoundRect(px, 8, pillW, 20, 6, badgeCol);
        tft.setTextColor(txtCol, badgeCol);
        tft.setTextDatum(MC_DATUM);
        tft.drawString(numStr, px + (pillW / 2), 18, 1);

        hdrTieX1 = px - 2;
        hdrTieX2 = cursorX + 2;
        cursorX -= (pillW + 6);
    }

    tft.drawLine(0, 36, 320, 36, tft.color565(55, 55, 55));

    // Cache last rendered state
    hdrLastTime     = currentBrowserTime;
    hdrLastWifi     = wifiOk;
    hdrLastBle      = isBleConnected;
    hdrLastSd       = sdOk;
    hdrLastTieCode  = tieCode;
    hdrLastTieCount = tieCount;
}

// Call in an app's loop — redraws only if something in the header changed
void updateGlobalHeader()
{
    bool wifiNow = (WiFi.status() == WL_CONNECTED);
    bool sdNow   = isSDReady();
    int tieCode = -1, tieCount = 0;
    if (headerCfg.showTieBadge) {
        hdrGetTieSummary(tieCode, tieCount);
    }

    bool changed = (headerCfg.showClock && hdrActiveTitle.length() == 0 && currentBrowserTime != hdrLastTime) ||
                   (headerCfg.showWifi && wifiNow != hdrLastWifi) ||
                   (headerCfg.showBle  && isBleConnected != hdrLastBle) ||
                   (headerCfg.showSd   && sdNow != hdrLastSd) ||
                   (headerCfg.showTieBadge && (tieCode != hdrLastTieCode || tieCount != hdrLastTieCount));

    if (changed) {
        drawGlobalHeader(hdrActiveTitle.c_str(), hdrActiveRightBtn.c_str(), hdrActiveRightBtnCol);
    }
}

// Call at the top of an app's touch handler
HeaderTouchResult handleGlobalHeaderTouch(int16_t tx, int16_t ty)
{
    if (ty > 38) return HDR_TOUCH_NONE;

    // 1. Right Button
    if (hdrActiveRightBtn.length() > 0 && tx >= 250) {
        return HDR_TOUCH_RIGHT_BTN;
    }

    // 2. BLE Pill Tap -> Force re-advertising when disconnected
    if (hdrBleX1 != -1 && tx >= hdrBleX1 && tx <= hdrBleX2) {
        if (!isBleConnected) {
            int cx = (hdrBleX1 + hdrBleX2) / 2;
            hdrDrawBlePill(cx, 18, true);
            restartBleAdvertising();
            delay(250);
            hdrDrawBlePill(cx, 18, false);
        }
        delay(200);
        return HDR_TOUCH_HANDLED;
    }

    // 3. TIE Badge Tap -> Jump straight to System Monitor
    if (hdrTieX1 != -1 && tx >= hdrTieX1 && tx <= hdrTieX2) {
        currentApp = APP_SYSTEM_STATS;
        delay(200);
        return HDR_TOUCH_HANDLED;
    }

    return HDR_TOUCH_NONE;
}

#endif
