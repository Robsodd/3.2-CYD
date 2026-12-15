#ifndef CAROUSEL_APP_H
#define CAROUSEL_APP_H

#include <Arduino.h>
#include <TFT_eSPI.h>
#include <Preferences.h>
#include <utility>
#include <vector>
#include "SDManager.h"
#include <TJpg_Decoder.h>
#include "Config.h"
#include "HeaderBar.h"

extern TFT_eSPI tft;
extern Preferences preferences;
extern AppState currentApp;
extern bool get_mapped_touch(int16_t &outX, int16_t &outY);

// External screen-loaded flags so carousel transitions force clean redraws
extern bool homeScreenLoaded;
extern bool fishtank_initialized;

// --- Carousel State ---
bool carouselActive = false;

struct CarouselItem {
    String id;        // Short key for NVS (e.g. "fish", "wea", "ftb", "sys", "photo")
    String label;
    bool isPhoto;
    AppState appId;
    bool enabled;
};

static std::vector<CarouselItem> carouselItems;
static bool carouselLoaded = false;
static int carouselIntervalSec = 30;
static int carouselCurrentIdx = -1;
static uint32_t carouselLastSwitch = 0;

// SD Photo Slideshow State
static std::vector<String> carouselPhotos;
static int carouselPhotoIdx = -1;
static bool photoScreenDrawn = false;

// Settings UI State
static bool carouselSettingsDrawn = false;
static const int intervalOptions[6] = {10, 15, 30, 60, 120, 300};

// ==========================================
// ICON FOR HOME SCREEN
// ==========================================
void draw_carousel_icon(int cx, int cy, uint16_t col, uint16_t bg)
{
    tft.drawRoundRect(cx - 8, cy - 6, 16, 12, 2, col);
    tft.fillTriangle(cx - 2, cy - 3, cx - 2, cy + 3, cx + 4, cy, col);
}

// ==========================================
// PERSISTENCE (NVS)
// ==========================================
static void seedDefaultCarouselItems()
{
    carouselItems.clear();
    carouselItems.push_back({"fish",  "Fish Tank",    false, APP_FISH_TANK,    true});
    carouselItems.push_back({"photo", "SD Photos",    true,  APP_PHOTO_VIEWER, true});
    carouselItems.push_back({"wea",   "Live Weather", false, APP_WEATHER,      true});
    carouselItems.push_back({"ftb",   "League Table", false, APP_FOOTBALL,     false});
    carouselItems.push_back({"sys",   "Sys Monitor",  false, APP_SYSTEM_STATS, true});
}

static void saveCarouselConfig()
{
    String orderStr = "";
    for (const auto &it : carouselItems) {
        orderStr += it.id + ":" + String(it.enabled ? 1 : 0) + ",";
    }
    preferences.begin("rainbow", false);
    preferences.putInt("car_sec", carouselIntervalSec);
    preferences.putString("car_ord", orderStr);
    preferences.end();
}

static void loadCarouselConfig()
{
    if (carouselLoaded) return;
    seedDefaultCarouselItems();

    preferences.begin("rainbow", true);
    carouselIntervalSec = preferences.getInt("car_sec", 30);
    String saved = preferences.getString("car_ord", "");
    preferences.end();

    if (saved.length() > 0) {
        std::vector<CarouselItem> reordered;
        int start = 0;
        while (start < (int)saved.length()) {
            int comma = saved.indexOf(',', start);
            if (comma == -1) comma = saved.length();
            String token = saved.substring(start, comma);
            start = comma + 1;

            int colon = token.indexOf(':');
            if (colon == -1) continue;
            String id = token.substring(0, colon);
            bool en = (token.substring(colon + 1).toInt() != 0);

            for (auto &def : carouselItems) {
                if (def.id == id) {
                    def.enabled = en;
                    reordered.push_back(def);
                    break;
                }
            }
        }
        // Append any newly added defaults that weren't in NVS yet
        for (const auto &def : carouselItems) {
            bool found = false;
            for (const auto &r : reordered) {
                if (r.id == def.id) { found = true; break; }
            }
            if (!found) reordered.push_back(def);
        }
        carouselItems = reordered;
    }

    carouselLoaded = true;
}

// ==========================================
// SD PHOTO SCANNER (uses SDManager remount & dotfile filtering)
// ==========================================
static void scanCarouselPhotos()
{
    carouselPhotos = getAllFiles("/carousel/photos", ".jpg");
    std::vector<String> jpegs = getAllFiles("/carousel/photos", ".jpeg");
    carouselPhotos.insert(carouselPhotos.end(), jpegs.begin(), jpegs.end());
    Serial.printf("[CAROUSEL] Found %d photos in /carousel/photos\n", (int)carouselPhotos.size());
}

// ==========================================
// CAROUSEL ENGINE (ADVANCE / TOGGLE / PAUSE)
// ==========================================
static void advanceCarousel()
{
    loadCarouselConfig();
    if (carouselItems.empty()) {
        carouselActive = false;
        return;
    }

    int count = (int)carouselItems.size();
    for (int step = 1; step <= count; step++) {
        int nextIdx = (carouselCurrentIdx + step) % count;
        const CarouselItem &item = carouselItems[nextIdx];
        if (!item.enabled) continue;

        if (item.isPhoto) {
            if (carouselPhotos.empty()) scanCarouselPhotos();
            if (carouselPhotos.empty()) continue; // Skip SD Photos if folder is empty

            carouselCurrentIdx = nextIdx;
            carouselPhotoIdx   = (carouselPhotoIdx + 1) % (int)carouselPhotos.size();
            photoScreenDrawn   = false;
            currentApp         = APP_PHOTO_VIEWER;
            carouselLastSwitch = millis();
            return;
        } else {
            carouselCurrentIdx = nextIdx;
            if (item.appId != currentApp) {
                // main.cpp's transition block calls resetAppScreen(lastApp) cleanly
                currentApp = item.appId;
            }
            carouselLastSwitch = millis();
            return;
        }
    }

    // Nothing enabled or available
    carouselActive = false;
}

void toggleCarouselMode()
{
    loadCarouselConfig();
    if (carouselActive) {
        carouselActive = false;
    } else {
        carouselActive = true;
        carouselLastSwitch = millis();

        // From Home or Carousel Settings, jump straight into the first slide
        if (currentApp == APP_HOME || currentApp == APP_CAROUSEL_SETTINGS) {
            homeScreenLoaded = false;
            carouselSettingsDrawn = false;
            advanceCarousel();
        } else {
            // Sync index to the active app so the next tick moves to the following slide
            for (int i = 0; i < (int)carouselItems.size(); i++) {
                if (carouselItems[i].appId == currentApp) {
                    carouselCurrentIdx = i;
                    break;
                }
            }
        }
    }
}

// Call whenever a touch is detected anywhere on screen
void carouselCheckUserTouch(int16_t tx, int16_t ty)
{
    if (!carouselActive) return;
    // Ignore taps on the header's carousel pill itself so it can toggle cleanly
    if (ty <= 38 && hdrCarX1 != -1 && tx >= hdrCarX1 && tx <= hdrCarX2) return;
    // Ignore the START/STOP button inside Carousel Settings to avoid double-toggling
    if (currentApp == APP_CAROUSEL_SETTINGS && ty >= 208) return;

    carouselActive = false;
}

// Call once per loop() in main.cpp
void run_carousel_tick()
{
    if (!carouselActive) return;
    if (millis() - carouselLastSwitch >= (uint32_t)carouselIntervalSec * 1000UL) {
        advanceCarousel();
    }
}

// ==========================================
// PHOTO VIEWER APP (APP_PHOTO_VIEWER)
// ==========================================
static void draw_current_carousel_photo()
{
    tft.fillScreen(TFT_BLACK);
    drawGlobalHeader("", "HOME");

    if (carouselPhotos.empty()) scanCarouselPhotos();
    if (carouselPhotos.empty()) {
        tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
        tft.setTextDatum(MC_DATUM);
        tft.drawString("No JPEGs in /carousel/photos", 160, 130, 2);
        return;
    }

    if (carouselPhotoIdx < 0 || carouselPhotoIdx >= (int)carouselPhotos.size()) {
        carouselPhotoIdx = 0;
    }
    String path = carouselPhotos[carouselPhotoIdx];

    // Auto-scale oversized JPEGs (keeping 320x240 at 1:1) and center below the 37px header
    uint16_t w = 0, h = 0;
    uint8_t scale = 1;
    if (TJpgDec.getSdJpgSize(&w, &h, path.c_str()) == JDR_OK) {
        while (scale < 8 && ((w / scale) > 320 || (h / scale) > 240)) {
            scale *= 2;
        }
    }

    int drawX = (w > 0) ? max(0, (320 - (int)(w / scale)) / 2) : 0;
    int drawY = (h > 0) ? (37 + max(0, (203 - (int)(h / scale)) / 2)) : 37;

    tft.setSwapBytes(true);
    TJpgDec.setJpgScale(scale);
    JRESULT res = TJpgDec.drawSdJpg(drawX, drawY, path.c_str());
    tft.setSwapBytes(false);

    if (res != JDR_OK) {
        Serial.printf("[CAROUSEL] JPEG decode err=%d for %s\n", (int)res, path.c_str());
        tft.setTextColor(TFT_ORANGE, TFT_BLACK);
        tft.setTextDatum(MC_DATUM);
        tft.drawString("JPG Error (use baseline)", 160, 130, 2);
    }
}

void run_photo_viewer_app()
{
    if (!photoScreenDrawn) {
        draw_current_carousel_photo();
        photoScreenDrawn = true;
    }

    updateGlobalHeader();

    int16_t tx, ty;
    if (!get_mapped_touch(tx, ty)) return;

    HeaderTouchResult hdrRes = handleGlobalHeaderTouch(tx, ty);
    if (hdrRes == HDR_TOUCH_RIGHT_BTN) {
        photoScreenDrawn = false;
        currentApp = APP_HOME;
        delay(200);
        return;
    }
    if (hdrRes == HDR_TOUCH_HANDLED) {
        if (currentApp != APP_PHOTO_VIEWER) photoScreenDrawn = false;
        return;
    }

    // Tapping the photo pauses carousel (via carouselCheckUserTouch) and skips to next photo
    if (ty > 38 && !carouselPhotos.empty()) {
        carouselPhotoIdx = (carouselPhotoIdx + 1) % (int)carouselPhotos.size();
        draw_current_carousel_photo();
        delay(250);
    }
}

// ==========================================
// CAROUSEL SETTINGS APP (APP_CAROUSEL_SETTINGS)
// ==========================================
static void draw_carousel_settings_screen()
{
    loadCarouselConfig();

    uint16_t bgCol   = tft.color565(18, 18, 18);
    uint16_t cardBg  = tft.color565(30, 32, 36);
    uint16_t btnCol  = tft.color565(48, 52, 60);
    uint16_t onCol   = tft.color565(45, 210, 115);
    uint16_t offCol  = tft.color565(80, 85, 95);

    tft.fillScreen(bgCol);
    drawGlobalHeader("CAROUSEL", "HOME");

    // 1. Time Per Slide Row (y = 40..66)
    tft.fillRoundRect(10, 40, 300, 26, 6, cardBg);
    tft.setTextColor(TFT_LIGHTGREY, cardBg);
    tft.setTextDatum(ML_DATUM);
    tft.drawString("Interval:", 18, 53, 2);

    tft.fillRoundRect(170, 43, 30, 20, 4, btnCol);
    tft.setTextColor(TFT_WHITE, btnCol);
    tft.setTextDatum(MC_DATUM);
    tft.drawString("-", 185, 53, 2);

    tft.setTextColor(TFT_CYAN, cardBg);
    tft.drawString(String(carouselIntervalSec) + "s", 238, 53, 2);

    tft.fillRoundRect(274, 43, 30, 20, 4, btnCol);
    tft.setTextColor(TFT_WHITE, btnCol);
    tft.drawString("+", 289, 53, 2);

    // 2. Ordered Playlist Rows (5 items, y = 70..205)
    int count = min((int)carouselItems.size(), 5);
    for (int i = 0; i < count; i++) {
        int y = 70 + (i * 27);
        const CarouselItem &it = carouselItems[i];

        tft.fillRoundRect(10, y, 226, 23, 5, cardBg);
        tft.fillRoundRect(11, y + 1, 5, 21, 2, it.enabled ? onCol : offCol);

        tft.setTextColor(it.enabled ? TFT_WHITE : offCol, cardBg);
        tft.setTextDatum(ML_DATUM);
        tft.drawString(it.label, 22, y + 11, 2);

        // ON/OFF badge
        tft.fillRoundRect(194, y + 3, 36, 17, 4, it.enabled ? onCol : offCol);
        tft.setTextColor(it.enabled ? TFT_BLACK : TFT_WHITE, it.enabled ? onCol : offCol);
        tft.setTextDatum(MC_DATUM);
        tft.drawString(it.enabled ? "ON" : "OFF", 212, y + 11, 1);

        // Move Up (^) button
        tft.fillRoundRect(242, y, 31, 23, 5, (i > 0) ? btnCol : cardBg);
        tft.setTextColor((i > 0) ? TFT_WHITE : offCol, (i > 0) ? btnCol : cardBg);
        tft.drawString("^", 257, y + 12, 2);

        // Move Down (v) button
        tft.fillRoundRect(279, y, 31, 23, 5, (i < count - 1) ? btnCol : cardBg);
        tft.setTextColor((i < count - 1) ? TFT_WHITE : offCol, (i < count - 1) ? btnCol : cardBg);
        tft.drawString("v", 294, y + 11, 2);
    }

    // 3. Bottom START / STOP Carousel Button (y = 208..236)
    uint16_t actCol = carouselActive ? tft.color565(200, 60, 60) : onCol;
    tft.fillRoundRect(10, 208, 300, 28, 6, actCol);
    tft.setTextColor(carouselActive ? TFT_WHITE : TFT_BLACK, actCol);
    tft.setTextDatum(MC_DATUM);
    tft.drawString(carouselActive ? "STOP CAROUSEL" : "START CAROUSEL", 160, 222, 2);
}

void run_carousel_settings_app()
{
    if (!carouselSettingsDrawn) {
        draw_carousel_settings_screen();
        carouselSettingsDrawn = true;
    }

    updateGlobalHeader();

    int16_t tx, ty;
    if (!get_mapped_touch(tx, ty)) return;

    HeaderTouchResult hdrRes = handleGlobalHeaderTouch(tx, ty);
    if (hdrRes == HDR_TOUCH_RIGHT_BTN) {
        carouselSettingsDrawn = false;
        currentApp = APP_HOME;
        delay(200);
        return;
    }
    if (hdrRes == HDR_TOUCH_HANDLED) {
        if (currentApp != APP_CAROUSEL_SETTINGS) carouselSettingsDrawn = false;
        return;
    }

    // 1. Interval +/- (y = 40..66)
    if (ty >= 40 && ty <= 66) {
        int curIdx = 2;
        for (int i = 0; i < 6; i++) {
            if (intervalOptions[i] == carouselIntervalSec) { curIdx = i; break; }
        }
        if (tx >= 165 && tx <= 210 && curIdx > 0) {
            carouselIntervalSec = intervalOptions[curIdx - 1];
            saveCarouselConfig();
            draw_carousel_settings_screen();
            delay(180);
        } else if (tx >= 268 && tx <= 310 && curIdx < 5) {
            carouselIntervalSec = intervalOptions[curIdx + 1];
            saveCarouselConfig();
            draw_carousel_settings_screen();
            delay(180);
        }
        return;
    }

    // 2. Playlist Item Toggle & Reorder (y = 70..205)
    if (ty >= 70 && ty < 205) {
        int idx = (ty - 70) / 27;
        int count = min((int)carouselItems.size(), 5);
        if (idx >= 0 && idx < count) {
            if (tx < 238) {
                // Toggle enabled
                carouselItems[idx].enabled = !carouselItems[idx].enabled;
            } else if (tx < 276 && idx > 0) {
                // Move Up
                std::swap(carouselItems[idx], carouselItems[idx - 1]);
            } else if (tx >= 276 && idx < count - 1) {
                // Move Down
                std::swap(carouselItems[idx], carouselItems[idx + 1]);
            }
            saveCarouselConfig();
            draw_carousel_settings_screen();
            delay(180);
        }
        return;
    }

    // 3. START / STOP Button (y = 208..236)
    if (ty >= 208) {
        toggleCarouselMode();
        if (currentApp == APP_CAROUSEL_SETTINGS) {
            draw_carousel_settings_screen();
        }
        delay(200);
    }
}

#endif