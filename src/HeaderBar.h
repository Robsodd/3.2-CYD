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

extern bool carouselActive;
extern void toggleCarouselMode();
extern bool get_mapped_touch(int16_t &outX, int16_t &outY);
extern void updateBrightness();
extern void playQuietBeep(int frequency, int volume, int duration);
extern void forceRedrawCurrentApp();

// --- Persistent Header Configuration ---
struct HeaderConfig {
    bool showClock   = true;
    bool showWifi    = true;
    bool showBle     = true;
    bool showSd      = true;
    bool showErr     = true;
    bool showQueue   = true;
    bool showOther   = true;
    bool showInact   = false;
    bool showIgnored = false;
    bool showOk      = true;
};

HeaderConfig headerCfg;
static bool headerCfgLoaded = false;

// --- Quick Controls (Brightness & Audio) Shared State ---
bool autoBrightness          = true;
int  manualBrightness        = 255; // 10..255
int  currentAppliedBrightness = 255;
int  masterVolume            = 60;  // 0..100%
bool quickControlsOpen       = false;

static bool quickControlsLoaded    = false;
static bool quickControlsNeedsDraw = false;
static bool quickControlsDragging  = false;

// --- Touch Result for Calling Apps ---
enum HeaderTouchResult {
    HDR_TOUCH_NONE = 0,
    HDR_TOUCH_HANDLED,   // Handled internally (Carousel, Sliders, BLE, or TIE badge)
    HDR_TOUCH_RIGHT_BTN  // Right button tapped (GEAR / HOME / DONE / BACK)
};

// --- Internal State & Dynamic Hitboxes ---
static String hdrActiveTitle = "";
static String hdrActiveRightBtn = "HOME";
static uint16_t hdrActiveRightBtnCol = 0;

static int hdrRightBtnX1 = 250;
static int hdrCarX1   = -1, hdrCarX2   = -1;
static int hdrQuickX1 = -1, hdrQuickX2 = -1;
static int hdrBleX1   = -1, hdrBleX2   = -1;
static int hdrTieX1   = -1, hdrTieX2   = -1;

static String hdrLastTime = "";
static bool hdrLastCar   = false;
static bool hdrLastQuick = false;
static bool hdrLastWifi  = false;
static bool hdrLastBle   = false;
static bool hdrLastSd    = false;
static int hdrLastErr = -1, hdrLastQueue = -1, hdrLastOther = -1;
static int hdrLastInact = -1, hdrLastIgn = -1, hdrLastOk = -1;

// --- Load / Save Header & Quick Controls Preferences ---
void loadHeaderConfig()
{
    if (headerCfgLoaded) return;
    preferences.begin("rainbow", true);
    headerCfg.showClock   = preferences.getBool("hdr_clk",  true);
    headerCfg.showWifi    = preferences.getBool("hdr_wifi", true);
    headerCfg.showBle     = preferences.getBool("hdr_ble",  true);
    headerCfg.showSd      = preferences.getBool("hdr_sd",   true);
    headerCfg.showErr     = preferences.getBool("hdr_err",  true);
    headerCfg.showQueue   = preferences.getBool("hdr_que",  true);
    headerCfg.showOther   = preferences.getBool("hdr_oth",  true);
    headerCfg.showInact   = preferences.getBool("hdr_ina",  false);
    headerCfg.showIgnored = preferences.getBool("hdr_ign",  false);
    headerCfg.showOk      = preferences.getBool("hdr_ok",   true);
    preferences.end();
    headerCfgLoaded = true;
}

void saveHeaderConfig()
{
    preferences.begin("rainbow", false);
    preferences.putBool("hdr_clk",  headerCfg.showClock);
    preferences.putBool("hdr_wifi", headerCfg.showWifi);
    preferences.putBool("hdr_ble",  headerCfg.showBle);
    preferences.putBool("hdr_sd",   headerCfg.showSd);
    preferences.putBool("hdr_err",  headerCfg.showErr);
    preferences.putBool("hdr_que",  headerCfg.showQueue);
    preferences.putBool("hdr_oth",  headerCfg.showOther);
    preferences.putBool("hdr_ina",  headerCfg.showInact);
    preferences.putBool("hdr_ign",  headerCfg.showIgnored);
    preferences.putBool("hdr_ok",   headerCfg.showOk);
    preferences.end();
}

void loadQuickControlsConfig()
{
    if (quickControlsLoaded) return;
    preferences.begin("rainbow", true);
    autoBrightness   = preferences.getBool("auto_br", true);
    manualBrightness = constrain(preferences.getInt("man_br", 255), 10, 255);
    masterVolume     = constrain(preferences.getInt("mst_vol", 60), 0, 100);
    preferences.end();
    quickControlsLoaded = true;
}

void saveQuickControlsConfig()
{
    preferences.begin("rainbow", false);
    preferences.putBool("auto_br", autoBrightness);
    preferences.putInt("man_br",   manualBrightness);
    preferences.putInt("mst_vol",  masterVolume);
    preferences.end();
}

// --- Mini Icon Renderers ---
static void hdrDrawGearIcon(int cx, int cy, uint16_t iconCol, uint16_t bgCol)
{
    tft.drawLine(cx - 7, cy,     cx + 7, cy,     iconCol);
    tft.drawLine(cx,     cy - 7, cx,     cy + 7, iconCol);
    tft.drawLine(cx - 5, cy - 5, cx + 5, cy + 5, iconCol);
    tft.drawLine(cx - 5, cy + 5, cx + 5, cy - 5, iconCol);

    tft.fillCircle(cx, cy, 5, iconCol);
    tft.fillCircle(cx, cy, 2, bgCol);
}

static void hdrDrawHomeIcon(int cx, int cy, uint16_t iconCol, uint16_t bgCol)
{
    tft.fillTriangle(cx, cy - 7, cx - 8, cy, cx + 8, cy, iconCol);
    tft.fillRect(cx - 5, cy, 11, 7, iconCol);
    tft.fillRect(cx - 2, cy + 3, 5, 4, bgCol);
}

static void hdrDrawCarouselPill(int cx, int cy, bool active)
{
    uint16_t pillBg  = tft.color565(32, 36, 44);
    uint16_t iconCol = active ? tft.color565(45, 210, 115)  // Green when active
                              : tft.color565(110, 115, 125); // Grey when paused

    tft.fillRoundRect(cx - 12, cy - 11, 24, 22, 6, pillBg);
    tft.drawRoundRect(cx - 12, cy - 11, 24, 22, 6, active ? iconCol : tft.color565(55, 60, 70));

    tft.fillTriangle(cx - 4, cy - 5, cx - 4, cy + 5, cx + 6, cy, iconCol);
}

static void hdrDrawQuickCtrlPill(int cx, int cy, bool open)
{
    uint16_t pillBg    = tft.color565(32, 36, 44);
    uint16_t borderCol = open ? tft.color565(0, 185, 255) : tft.color565(55, 60, 70);
    uint16_t iconCol   = open ? tft.color565(0, 210, 255) : tft.color565(200, 208, 220);

    tft.fillRoundRect(cx - 12, cy - 11, 24, 22, 6, pillBg);
    tft.drawRoundRect(cx - 12, cy - 11, 24, 22, 6, borderCol);

    // Top mini slider (brightness)
    tft.drawFastHLine(cx - 7, cy - 4, 15, iconCol);
    tft.fillCircle(cx + 3, cy - 4, 2, tft.color565(255, 195, 40));

    // Bottom mini slider (audio)
    tft.drawFastHLine(cx - 7, cy + 4, 15, iconCol);
    tft.fillCircle(cx - 3, cy + 4, 2, tft.color565(0, 185, 255));
}

static void hdrDrawBlePill(int cx, int cy, bool pulsing)
{
    uint16_t pillBg  = tft.color565(32, 36, 44);
    uint16_t iconCol = pulsing        ? tft.color565(255, 195, 40)
                     : isBleConnected ? tft.color565(0, 175, 255)
                                      : tft.color565(110, 115, 125);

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
    tft.fillRect(x,      cy + 2, 3, 5,  col);
    tft.fillRect(x + 5,  cy - 2, 3, 9,  col);
    tft.fillRect(x + 10, cy - 6, 3, 13, col);
}

static void hdrDrawSdIcon(int rightX, int cy, bool mounted)
{
    uint16_t col = mounted ? tft.color565(80, 180, 255) : tft.color565(80, 84, 92);
    int x = rightX - 13;
    int y = cy - 7;
    tft.drawRect(x, y, 12, 14, col);
    tft.fillRect(x + 2, y + 2, 2, 4, col);
    tft.fillRect(x + 5, y + 2, 2, 4, col);
    tft.fillRect(x + 8, y + 2, 2, 4, col);
}

static void hdrGetTieCounts(int &err, int &queue, int &other, int &inact, int &ign, int &ok)
{
    err = queue = other = inact = ign = ok = 0;
    uint32_t now = millis();

    for (const auto &inst : monitorInstances) {
        for (const auto &comp : inst.components) {
            bool isIgnored = (comp.ignoreUntil != 0) &&
                             (comp.status == comp.ignoredStatus) &&
                             (comp.ignoreUntil == 0xFFFFFFFFUL || (int32_t)(now - comp.ignoreUntil) < 0);

            if (isIgnored)             ign++;
            else if (comp.status == 0) err++;
            else if (comp.status == 2) queue++;
            else if (comp.status == 1) ok++;
            else if (comp.status == 3) inact++;
            else                       other++;
        }
    }
}

static void hdrDrawStatusPill(int &cursorX, int leftLimit, int count, uint16_t bgCol, uint16_t txtCol)
{
    if (count <= 0) return;

    String numStr = (count > 99) ? "99+" : String(count);
    int pillW = max(20, (int)(numStr.length() * 7) + 8);
    int px = cursorX - pillW;

    if (px < leftLimit) return;

    tft.fillRoundRect(px, 8, pillW, 20, 6, bgCol);
    tft.setTextColor(txtCol, bgCol);
    tft.setTextDatum(MC_DATUM);
    tft.drawString(numStr, px + (pillW / 2), 18, 1);

    if (hdrTieX2 == -1) hdrTieX2 = cursorX + 2;
    hdrTieX1 = px - 2;
    cursorX = px - 4;
}

// Forward declaration for close helper
void closeQuickControls();

// --- Main Draw Function ---
void drawGlobalHeader(const char *leftTitle = "", const char *rightBtnLabel = "HOME", uint16_t rightBtnCol = 0)
{
    loadHeaderConfig();

    hdrActiveTitle = String(leftTitle);
    hdrActiveRightBtn = String(rightBtnLabel);
    hdrActiveRightBtnCol = (rightBtnCol == 0) ? tft.color565(45, 48, 54) : rightBtnCol;

    hdrCarX1   = hdrCarX2   = -1;
    hdrQuickX1 = hdrQuickX2 = -1;
    hdrBleX1   = hdrBleX2   = -1;
    hdrTieX1   = hdrTieX2   = -1;

    uint16_t bgCol = tft.color565(18, 18, 18);
    bool wifiOk    = (WiFi.status() == WL_CONNECTED);
    bool sdOk      = isSDReady();

    int err, queue, other, inact, ign, ok;
    hdrGetTieCounts(err, queue, other, inact, ign, ok);

    tft.fillRect(0, 0, 320, 36, bgCol);

    // 1. Left: Page Title OR Clock
    int leftLimit = 6;
    tft.setTextDatum(ML_DATUM);
    if (hdrActiveTitle.length() > 0) {
        tft.setTextColor(TFT_WHITE, bgCol);
        tft.drawString(hdrActiveTitle, 10, 18, 2);
        leftLimit = 14 + (hdrActiveTitle.length() * 8);
    } else if (headerCfg.showClock) {
        tft.setTextColor(TFT_CYAN, bgCol);
        tft.drawString(currentBrowserTime, 10, 18, 2);
        leftLimit = 58;
    }

    // 2. Right Button (Compact 28x28 GEAR/HOME icon OR 60x28 text button)
    int cursorX = 312;
    hdrRightBtnX1 = 321;

    if (hdrActiveRightBtn == "GEAR" || hdrActiveRightBtn == "HOME") {
        tft.fillRoundRect(286, 4, 28, 28, 6, hdrActiveRightBtnCol);
        if (hdrActiveRightBtn == "GEAR") {
            hdrDrawGearIcon(300, 18, TFT_WHITE, hdrActiveRightBtnCol);
        } else {
            hdrDrawHomeIcon(300, 18, TFT_WHITE, hdrActiveRightBtnCol);
        }
        hdrRightBtnX1 = 282;
        cursorX = 280;
    } else if (hdrActiveRightBtn.length() > 0) {
        tft.fillRoundRect(255, 4, 60, 28, 6, hdrActiveRightBtnCol);
        tft.setTextColor(TFT_WHITE, hdrActiveRightBtnCol);
        tft.setTextDatum(MC_DATUM);
        tft.drawString(hdrActiveRightBtn, 285, 18, 2);
        hdrRightBtnX1 = 250;
        cursorX = 248;
    }

    // 2b. Permanent Carousel Toggle Pill
    if (cursorX - 24 >= leftLimit) {
        int cx = cursorX - 12;
        hdrDrawCarouselPill(cx, 18, carouselActive);
        hdrCarX1 = cx - 14;
        hdrCarX2 = cx + 14;
        cursorX -= 28;
    }

    // 2c. Permanent Brightness & Audio Sliders Pill
    if (cursorX - 24 >= leftLimit) {
        int cx = cursorX - 12;
        hdrDrawQuickCtrlPill(cx, 18, quickControlsOpen);
        hdrQuickX1 = cx - 14;
        hdrQuickX2 = cx + 14;
        cursorX -= 28;
    }

    // 3. System Icons (packed right-to-left)
    if (headerCfg.showBle && (cursorX - 36 >= leftLimit)) {
        int cx = cursorX - 18;
        hdrDrawBlePill(cx, 18, false);
        hdrBleX1 = cx - 20;
        hdrBleX2 = cx + 20;
        cursorX -= 42;
    }

    if (headerCfg.showWifi && (cursorX - 16 >= leftLimit)) {
        hdrDrawWifiIcon(cursorX, 18, wifiOk);
        cursorX -= 22;
    }

    if (headerCfg.showSd && (cursorX - 14 >= leftLimit)) {
        hdrDrawSdIcon(cursorX, 18, sdOk);
        cursorX -= 20;
    }

    // 4. Per-Status TIE Pills
    if (headerCfg.showOk)      hdrDrawStatusPill(cursorX, leftLimit, ok,    tft.color565(0, 200, 81),    TFT_BLACK);
    if (headerCfg.showInact)   hdrDrawStatusPill(cursorX, leftLimit, inact, tft.color565(158, 158, 158), TFT_BLACK);
    if (headerCfg.showIgnored) hdrDrawStatusPill(cursorX, leftLimit, ign,   tft.color565(0, 180, 216),   TFT_BLACK);
    if (headerCfg.showOther)   hdrDrawStatusPill(cursorX, leftLimit, other, tft.color565(255, 255, 0),   TFT_BLACK);
    if (headerCfg.showQueue)   hdrDrawStatusPill(cursorX, leftLimit, queue, tft.color565(153, 0, 204),   TFT_WHITE);
    if (headerCfg.showErr)     hdrDrawStatusPill(cursorX, leftLimit, err,   tft.color565(255, 68, 68),   TFT_WHITE);

    tft.drawLine(0, 36, 320, 36, tft.color565(55, 55, 55));

    // Cache last rendered state
    hdrLastTime  = currentBrowserTime;
    hdrLastCar   = carouselActive;
    hdrLastQuick = quickControlsOpen;
    hdrLastWifi  = wifiOk;
    hdrLastBle   = isBleConnected;
    hdrLastSd    = sdOk;
    hdrLastErr   = err;
    hdrLastQueue = queue;
    hdrLastOther = other;
    hdrLastInact = inact;
    hdrLastIgn   = ign;
    hdrLastOk    = ok;
}

void updateGlobalHeader()
{
    bool wifiNow = (WiFi.status() == WL_CONNECTED);
    bool sdNow   = isSDReady();
    int err, queue, other, inact, ign, ok;
    hdrGetTieCounts(err, queue, other, inact, ign, ok);

    bool changed = (carouselActive != hdrLastCar) ||
                   (quickControlsOpen != hdrLastQuick) ||
                   (headerCfg.showClock   && hdrActiveTitle.length() == 0 && currentBrowserTime != hdrLastTime) ||
                   (headerCfg.showWifi    && wifiNow != hdrLastWifi) ||
                   (headerCfg.showBle     && isBleConnected != hdrLastBle) ||
                   (headerCfg.showSd      && sdNow != hdrLastSd) ||
                   (headerCfg.showErr     && err   != hdrLastErr) ||
                   (headerCfg.showQueue   && queue != hdrLastQueue) ||
                   (headerCfg.showOther   && other != hdrLastOther) ||
                   (headerCfg.showInact   && inact != hdrLastInact) ||
                   (headerCfg.showIgnored && ign   != hdrLastIgn) ||
                   (headerCfg.showOk      && ok    != hdrLastOk);

    if (changed) {
        drawGlobalHeader(hdrActiveTitle.c_str(), hdrActiveRightBtn.c_str(), hdrActiveRightBtnCol);
    }
}

HeaderTouchResult handleGlobalHeaderTouch(int16_t tx, int16_t ty)
{
    if (ty > 38) return HDR_TOUCH_NONE;

    // 1. Right Button (GEAR / HOME / DONE / BACK)
    if (hdrActiveRightBtn.length() > 0 && tx >= hdrRightBtnX1) {
        return HDR_TOUCH_RIGHT_BTN;
    }

    // 1b. Permanent Carousel Pill Tap -> Start / Pause Carousel
    if (hdrCarX1 != -1 && tx >= hdrCarX1 && tx <= hdrCarX2) {
        toggleCarouselMode();
        drawGlobalHeader(hdrActiveTitle.c_str(), hdrActiveRightBtn.c_str(), hdrActiveRightBtnCol);
        delay(200);
        return HDR_TOUCH_HANDLED;
    }

    // 1c. Permanent Brightness & Audio Sliders Pill -> Open / Close Popup
    if (hdrQuickX1 != -1 && tx >= hdrQuickX1 && tx <= hdrQuickX2) {
        if (quickControlsOpen) {
            closeQuickControls();
        } else {
            loadQuickControlsConfig();
            quickControlsOpen      = true;
            quickControlsNeedsDraw = true;
            quickControlsDragging  = false;
            drawGlobalHeader(hdrActiveTitle.c_str(), hdrActiveRightBtn.c_str(), hdrActiveRightBtnCol);
        }
        delay(200);
        return HDR_TOUCH_HANDLED;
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

    // 3. Any TIE Status Pill Tap -> Jump straight to System Monitor
    if (hdrTieX1 != -1 && tx >= hdrTieX1 && tx <= hdrTieX2) {
        currentApp = APP_SYSTEM_STATS;
        delay(200);
        return HDR_TOUCH_HANDLED;
    }

    return HDR_TOUCH_NONE;
}

// ==========================================
// QUICK CONTROLS POPUP (BRIGHTNESS & AUDIO)
// ==========================================
static const int QC_X = 24;
static const int QC_Y = 44;
static const int QC_W = 272;
static const int QC_H = 164;
static const int QC_SLIDER_X = 40;
static const int QC_SLIDER_W = 240;

static void qcDrawSlider(int y, int val, int minVal, int maxVal, uint16_t fillCol, uint16_t bgCol)
{
    uint16_t trackBg = tft.color565(50, 55, 65);
    int pctPx = map(constrain(val, minVal, maxVal), minVal, maxVal, 0, QC_SLIDER_W);

    // Clear full slider band to avoid ghosting when dragging
    tft.fillRect(QC_SLIDER_X - 10, y - 10, QC_SLIDER_W + 20, 21, bgCol);

    // Track background & active fill
    tft.fillRoundRect(QC_SLIDER_X, y - 4, QC_SLIDER_W, 8, 4, trackBg);
    if (pctPx > 4) {
        tft.fillRoundRect(QC_SLIDER_X, y - 4, pctPx, 8, 4, fillCol);
    }

    // Draggable thumb
    int knobX = QC_SLIDER_X + pctPx;
    tft.fillCircle(knobX, y, 8, TFT_WHITE);
    tft.fillCircle(knobX, y, 5, fillCol);
}

static void qcDrawBrightnessRow()
{
    uint16_t cardBg   = tft.color565(24, 27, 33);
    uint16_t amberCol = tft.color565(255, 195, 40);
    uint16_t greenCol = tft.color565(45, 210, 115);
    uint16_t mutedCol = tft.color565(120, 130, 145);

    // Label + percentage + AUTO checkbox row
    tft.fillRect(QC_X + 6, QC_Y + 32, QC_W - 12, 26, cardBg);

    int activeBr = autoBrightness ? currentAppliedBrightness : manualBrightness;
    int pct = map(constrain(activeBr, 10, 255), 10, 255, 4, 100);

    tft.setTextDatum(ML_DATUM);
    tft.setTextColor(TFT_WHITE, cardBg);
    tft.drawString("Brightness", QC_X + 12, QC_Y + 45, 2);

    tft.setTextColor(autoBrightness ? greenCol : amberCol, cardBg);
    tft.drawString(String(pct) + "%", QC_X + 104, QC_Y + 45, 2);

    // AUTO Checkbox (x = 216..284, y = 78..98)
    int cbX = QC_X + 194;
    int cbY = QC_Y + 37;
    if (autoBrightness) {
        tft.fillRoundRect(cbX, cbY, 16, 16, 3, greenCol);
        // Checkmark
        tft.drawLine(cbX + 3, cbY + 8,  cbX + 6,  cbY + 12, TFT_BLACK);
        tft.drawLine(cbX + 4, cbY + 8,  cbX + 7,  cbY + 12, TFT_BLACK);
        tft.drawLine(cbX + 6, cbY + 12, cbX + 13, cbY + 4,  TFT_BLACK);
        tft.drawLine(cbX + 7, cbY + 12, cbX + 13, cbY + 5,  TFT_BLACK);
    } else {
        tft.fillRoundRect(cbX, cbY, 16, 16, 3, tft.color565(40, 44, 52));
        tft.drawRoundRect(cbX, cbY, 16, 16, 3, mutedCol);
    }

    tft.setTextColor(autoBrightness ? TFT_WHITE : mutedCol, cardBg);
    tft.drawString("AUTO", cbX + 21, QC_Y + 45, 2);

    // Slider track
    qcDrawSlider(QC_Y + 72, activeBr, 10, 255, autoBrightness ? mutedCol : amberCol, cardBg);
}

static void qcDrawVolumeRow()
{
    uint16_t cardBg  = tft.color565(24, 27, 33);
    uint16_t aquaCol = tft.color565(0, 185, 255);
    uint16_t muteCol = tft.color565(220, 75, 75);
    uint16_t btnBg   = tft.color565(46, 52, 64);

    // Label + percentage + TEST button row
    tft.fillRect(QC_X + 6, QC_Y + 94, QC_W - 12, 26, cardBg);

    tft.setTextDatum(ML_DATUM);
    tft.setTextColor(TFT_WHITE, cardBg);
    tft.drawString("Audio", QC_X + 12, QC_Y + 107, 2);

    if (masterVolume == 0) {
        tft.setTextColor(muteCol, cardBg);
        tft.drawString("MUTE", QC_X + 70, QC_Y + 107, 2);
    } else {
        tft.setTextColor(aquaCol, cardBg);
        tft.drawString(String(masterVolume) + "%", QC_X + 70, QC_Y + 107, 2);
    }

    // Small TEST tone button
    tft.fillRoundRect(QC_X + 210, QC_Y + 97, 50, 20, 5, btnBg);
    tft.setTextDatum(MC_DATUM);
    tft.setTextColor(TFT_WHITE, btnBg);
    tft.drawString("TEST", QC_X + 235, QC_Y + 107, 1);

    // Slider track
    qcDrawSlider(QC_Y + 136, masterVolume, 0, 100, (masterVolume == 0) ? muteCol : aquaCol, cardBg);
}

static void drawQuickControlsPopup()
{
    uint16_t cardBg    = tft.color565(24, 27, 33);
    uint16_t borderCol = tft.color565(80, 92, 110);
    uint16_t closeBg   = tft.color565(55, 60, 70);

    // Subtle dark frame shadow + main card
    tft.drawRoundRect(QC_X - 2, QC_Y - 2, QC_W + 4, QC_H + 4, 11, TFT_BLACK);
    tft.drawRoundRect(QC_X - 1, QC_Y - 1, QC_W + 2, QC_H + 2, 10, TFT_BLACK);
    tft.fillRoundRect(QC_X, QC_Y, QC_W, QC_H, 10, cardBg);
    tft.drawRoundRect(QC_X, QC_Y, QC_W, QC_H, 10, borderCol);

    // Popup Header
    tft.setTextDatum(ML_DATUM);
    tft.setTextColor(TFT_WHITE, cardBg);
    tft.drawString("QUICK CONTROLS", QC_X + 12, QC_Y + 15, 2);

    // Close (X) button
    tft.fillRoundRect(QC_X + QC_W - 30, QC_Y + 5, 24, 20, 5, closeBg);
    tft.setTextDatum(MC_DATUM);
    tft.setTextColor(TFT_WHITE, closeBg);
    tft.drawString("X", QC_X + QC_W - 18, QC_Y + 15, 2);

    tft.drawFastHLine(QC_X + 8, QC_Y + 29, QC_W - 16, tft.color565(48, 54, 66));

    qcDrawBrightnessRow();
    qcDrawVolumeRow();
}

void closeQuickControls()
{
    if (!quickControlsOpen) return;
    quickControlsOpen      = false;
    quickControlsNeedsDraw = false;
    quickControlsDragging  = false;
    saveQuickControlsConfig();
    forceRedrawCurrentApp();
}

void run_quick_controls_popup()
{
    if (quickControlsNeedsDraw) {
        drawQuickControlsPopup();
        quickControlsNeedsDraw = false;
    }

    updateGlobalHeader();

    int16_t tx, ty;
    if (!get_mapped_touch(tx, ty)) {
        quickControlsDragging = false;
        return;
    }

    // 1. Header taps while popup is open
    if (ty <= 38) {
        if (!quickControlsDragging) {
            if (hdrQuickX1 != -1 && tx >= hdrQuickX1 && tx <= hdrQuickX2) {
                closeQuickControls();
                delay(220);
                return;
            }
            AppState before = currentApp;
            closeQuickControls();
            HeaderTouchResult res = handleGlobalHeaderTouch(tx, ty);
            if (res == HDR_TOUCH_RIGHT_BTN && before != APP_HOME) {
                currentApp = APP_HOME;
                forceRedrawCurrentApp();
                delay(200);
            }
        }
        return;
    }

    // 2. Tap outside popup card -> close (ignored while actively dragging a slider)
    if (tx < QC_X || tx > QC_X + QC_W || ty < QC_Y || ty > QC_Y + QC_H) {
        if (!quickControlsDragging) {
            closeQuickControls();
            delay(200);
        }
        return;
    }

    // 3. Close (X) button
    if (ty <= QC_Y + 30 && tx >= QC_X + QC_W - 38) {
        closeQuickControls();
        delay(220);
        return;
    }

    // 4. AUTO Brightness checkbox (y = 76..102, x >= 210)
    if (!quickControlsDragging && ty >= QC_Y + 32 && ty <= QC_Y + 58 && tx >= QC_X + 186) {
        autoBrightness = !autoBrightness;
        updateBrightness();
        qcDrawBrightnessRow();
        delay(220);
        return;
    }

    // 5. Brightness slider drag / tap (y = 102..134)
    if (ty >= QC_Y + 58 && ty <= QC_Y + 90) {
        quickControlsDragging = true;
        int clampedX = constrain(tx, QC_SLIDER_X, QC_SLIDER_X + QC_SLIDER_W);
        int newBr = map(clampedX, QC_SLIDER_X, QC_SLIDER_X + QC_SLIDER_W, 10, 255);
        if (newBr <= 14)  newBr = 10;
        if (newBr >= 250) newBr = 255;

        if (autoBrightness || abs(newBr - manualBrightness) >= 2) {
            autoBrightness   = false;
            manualBrightness = newBr;
            updateBrightness();
            qcDrawBrightnessRow();
        }
        return;
    }

    // 6. Audio TEST button (y = 136..164, x >= 228)
    if (!quickControlsDragging && ty >= QC_Y + 92 && ty <= QC_Y + 120 && tx >= QC_X + 204) {
        playQuietBeep(880, 30, 120);
        delay(200);
        return;
    }

    // 7. Audio volume slider drag / tap (y = 164..204)
    if (ty >= QC_Y + 120 && ty <= QC_Y + QC_H) {
        quickControlsDragging = true;
        int clampedX = constrain(tx, QC_SLIDER_X, QC_SLIDER_X + QC_SLIDER_W);
        int newVol = map(clampedX, QC_SLIDER_X, QC_SLIDER_X + QC_SLIDER_W, 0, 100);
        if (newVol <= 2)  newVol = 0;
        if (newVol >= 98) newVol = 100;

        if (newVol != masterVolume) {
            masterVolume = newVol;
            qcDrawVolumeRow();
        }
        return;
    }
}

#endif