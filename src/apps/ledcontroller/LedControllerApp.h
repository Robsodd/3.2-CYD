#ifndef LED_CONTROLLER_APP_H
#define LED_CONTROLLER_APP_H

#include <Arduino.h>
#include <WiFiClient.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <Preferences.h>
#include <TFT_eSPI.h>
#include <vector>
#include "Config.h"
#include "HeaderBar.h"
#include "SDManager.h"

extern TFT_eSPI tft;
extern Preferences preferences;
extern AppState currentApp;
extern bool get_mapped_touch(int16_t &outX, int16_t &outY);

void draw_led_icon(int cx, int cy, uint16_t col, uint16_t bg) {
    tft.fillCircle(cx, cy - 2, 5, col);
    tft.fillRect(cx - 3, cy + 3, 6, 3, col);
    tft.drawLine(cx - 2, cy + 7, cx + 2, cy + 7, col);
}

// --- Views ---
enum LedView {
    LED_VIEW_MAIN = 0,
    LED_VIEW_SETTINGS = 1,
    LED_VIEW_ADD_IP = 2
};

// --- Dynamic Stand Storage ---
struct LedStand {
    String name;
    String ip;
    bool enabled;
};

static std::vector<LedStand> ledStands;
static bool standsLoaded = false;
static String activeLedConfigPath = ""; // Remembers exact filename found on SD
static int editingStandIdx = -1;        // -1 = adding new stand, >= 0 = editing existing

static LedView activeLedView = LED_VIEW_MAIN;
static bool ledScreenLoaded = false;
static bool ledDataFetched = false;
static JsonDocument animDoc;

// --- Async Fetch & Spinner State ---
static volatile bool ledFetchInProgress = false;
static volatile bool ledFetchAttempted  = false;
static String ledFetchIp = "";
static uint32_t lastSpinnerFrame = 0;
static int spinnerStep = 0;
static bool ledLoadingScreenDrawn = false;

static int currentAnimIdx = 0;
static int ctrlPage = 0;
static int masterBrightness = 80; // 1-100% in UI, sent as 0.01-1.00
static String current_anim_id = "";
static uint32_t last_cmd_time = 0;
static String ipInputBuffer = "192.168.1.";

// --- Dynamic Control Storage ---
enum LedCtrlType {
    CTRL_BRIGHTNESS = 0,
    CTRL_SLIDER = 1,
    CTRL_COLOR = 2
};

struct LedControl {
    LedCtrlType type;
    String key;
    String label;
    int minVal;
    int maxVal;
    int val;
    uint32_t colorHex;
};

static LedControl ledControls[10];
static int ledControlCount = 0;

// Slider drag tracking
static int draggingCtrlIdx = -1;
static int lastSentVal = -1;

// 8 Preset Color Swatches
static const uint32_t colorPresets[8] = {
    0xFF0000, // Red
    0xFF7700, // Orange
    0xFFEE00, // Yellow
    0x00FF44, // Green
    0x00EEFF, // Cyan
    0x0055FF, // Blue
    0xCC00FF, // Magenta
    0xFFFFFF  // White
};

static uint16_t hex24To565(uint32_t hex)
{
    return tft.color565((hex >> 16) & 0xFF, (hex >> 8) & 0xFF, hex & 0xFF);
}

static String getNextStandName()
{
    for (int n = 1; n <= 9; n++) {
        String candidate = "S" + String(n);
        bool exists = false;
        for (const auto &s : ledStands) {
            if (s.name == candidate) { exists = true; break; }
        }
        if (!exists) return candidate;
    }
    return "S" + String(ledStands.size() + 1);
}

// ==========================================
// PERSISTENT STAND STORAGE (SD-FIRST + NVS)
// ==========================================
static void saveLedStandsToNvs()
{
    String raw = "";
    for (const auto &s : ledStands) {
        raw += s.name + "|" + s.ip + "|" + String(s.enabled ? 1 : 0) + "\n";
    }
    preferences.begin("rainbow", false);
    preferences.putString("led_stands", raw);
    preferences.end();
}

static void saveLedStands()
{
    // 1. Always save to NVS as fallback
    saveLedStandsToNvs();

    // 2. Write back to SD card if mounted
    if (isSDReady()) {
        JsonDocument doc;
        JsonArray arr = doc["stands"].to<JsonArray>();
        for (const auto &s : ledStands) {
            JsonObject obj = arr.add<JsonObject>();
            obj["name"]    = s.name;
            obj["ip"]      = s.ip;
            obj["enabled"] = s.enabled;
        }

        String out;
        serializeJsonPretty(doc, out);

        if (activeLedConfigPath.length() == 0) {
            activeLedConfigPath = "/ledcontroller/config/stands.json";
        }
        writeTextFile(activeLedConfigPath.c_str(), out);
    }
}

static void loadLedStands()
{
    if (standsLoaded) return;
    ledStands.clear();

    // 1. Try SD Card first (/ledcontroller/config/*)
    if (isSDReady()) {
        String cfgFile = getFirstFile("/ledcontroller/config");
        if (cfgFile.length() > 0) {
            activeLedConfigPath = cfgFile;
            String content = readTextFile(cfgFile.c_str());
            JsonDocument doc;
            if (!deserializeJson(doc, content) && doc["stands"].is<JsonArray>()) {
                for (JsonObject obj : doc["stands"].as<JsonArray>()) {
                    LedStand s;
                    s.name    = obj["name"] | getNextStandName();
                    s.ip      = obj["ip"] | "";
                    s.enabled = obj["enabled"] | true;
                    if (s.ip.length() > 0) {
                        ledStands.push_back(s);
                    }
                }
                if (!ledStands.empty()) {
                    saveLedStandsToNvs(); // Mirror SD config to NVS
                    standsLoaded = true;
                    Serial.println("[LED App] Loaded stands from SD: " + cfgFile);
                    return;
                }
            }
        }
    }

    // 2. Fallback to NVS (or seed defaults on first boot)
    preferences.begin("rainbow", true);
    bool hasKey = preferences.isKey("led_stands");
    String raw = preferences.getString("led_stands", "");
    preferences.end();

    if (!hasKey) {
        ledStands.push_back({"S1", "192.168.1.96",  true});
        ledStands.push_back({"S2", "192.168.1.104", true});
        saveLedStands();
    } else {
        int start = 0;
        while (start < (int)raw.length()) {
            int end = raw.indexOf('\n', start);
            if (end == -1) end = raw.length();
            String line = raw.substring(start, end);
            line.trim();
            start = end + 1;
            if (line.length() == 0) continue;

            int p1 = line.indexOf('|');
            int p2 = (p1 != -1) ? line.indexOf('|', p1 + 1) : -1;
            if (p1 == -1 || p2 == -1) continue;

            ledStands.push_back({
                line.substring(0, p1),
                line.substring(p1 + 1, p2),
                (line.substring(p2 + 1).toInt() != 0)
            });
        }
    }
    standsLoaded = true;
}

// ==========================================
// ASYNC JSON FETCH & LOADING SPINNER
// ==========================================
static void ledFetchTask(void *param)
{
    WiFiClient client;
    HTTPClient http;
    http.setTimeout(3500);
    http.begin(client, "http://" + ledFetchIp + "/animations.json");

    int httpCode = http.GET();
    if (httpCode == HTTP_CODE_OK) {
        String payload = http.getString();
        DeserializationError err = deserializeJson(animDoc, payload);
        ledDataFetched = (!err && animDoc.is<JsonArray>() && animDoc.size() > 0);
        Serial.println(ledDataFetched ? "[LED App] JSON cached!" : "[LED App] JSON parse error!");
    } else {
        ledDataFetched = false;
        Serial.printf("[LED App] Fetch failed: %d\n", httpCode);
    }
    http.end();

    ledFetchInProgress = false;
    vTaskDelete(NULL);
}

static void start_led_fetch()
{
    if (ledFetchInProgress) return;
    loadLedStands();

    if (ledStands.empty()) {
        ledDataFetched = false;
        ledFetchAttempted = true;
        return;
    }

    ledFetchIp = ledStands[0].ip;
    for (const auto &s : ledStands) {
        if (s.enabled) { ledFetchIp = s.ip; break; }
    }

    ledFetchAttempted = true;
    ledFetchInProgress = true;
    ledLoadingScreenDrawn = false;
    ledScreenLoaded = false; // Force redraw when fetch completes
    ledControlCount = 0;     // Force load_controls_for_anim() after fetch finishes
    spinnerStep = 0;

    xTaskCreatePinnedToCore(ledFetchTask, "ledFetch", 8192, NULL, 1, NULL, 0);
}

static void draw_led_loading_frame()
{
    uint16_t bgCol = tft.color565(18, 18, 18);

    if (!ledLoadingScreenDrawn) {
        tft.fillScreen(bgCol);
        drawGlobalHeader("LED CTRL", "HOME");

        tft.setTextColor(TFT_WHITE, bgCol);
        tft.setTextDatum(MC_DATUM);
        tft.drawString("Connecting to Stand...", 160, 165, 2);

        tft.setTextColor(tft.color565(130, 135, 145), bgCol);
        tft.drawString(ledFetchIp, 160, 186, 2);
        ledLoadingScreenDrawn = true;
    }

    if (millis() - lastSpinnerFrame < 80) return;
    lastSpinnerFrame = millis();

    const int cx = 160, cy = 112, radius = 22;
    for (int i = 0; i < 8; i++) {
        float angle = (i * 45.0f) * (PI / 180.0f);
        int dx = cx + (int)(cos(angle) * radius);
        int dy = cy + (int)(sin(angle) * radius);

        int dist = (i - spinnerStep + 8) % 8;
        uint16_t dotCol = (dist == 0) ? TFT_CYAN
                        : (dist == 1) ? tft.color565(0, 160, 210)
                        : (dist == 2) ? tft.color565(0, 95, 140)
                                      : tft.color565(45, 48, 56);
        int dotR = (dist == 0) ? 5 : 4;

        tft.fillCircle(dx, dy, 5, bgCol);
        tft.fillCircle(dx, dy, dotR, dotCol);
    }

    spinnerStep = (spinnerStep + 1) % 8;
}

// ==========================================
// STATUS BAR & HTTP COMMAND SENDER
// ==========================================
static void set_led_status(const String &msg, uint16_t color565 = TFT_LIGHTGREY)
{
    uint16_t barBg = tft.color565(24, 26, 30);
    tft.fillRect(58, 214, 180, 26, barBg);
    tft.setTextColor(color565, barBg);
    tft.setTextDatum(ML_DATUM);
    String clipped = msg;
    if (clipped.length() > 22) clipped = clipped.substring(0, 21) + ".";
    tft.drawString(clipped, 62, 227, 2);
}

static void send_stand_get(const String &endpoint, const String &actionName)
{
    set_led_status("Sending " + actionName + "...", TFT_YELLOW);

    WiFiClient client;
    bool anyEnabled = false;
    bool success = false;

    for (const auto &s : ledStands) {
        if (!s.enabled) continue;
        anyEnabled = true;

        HTTPClient http;
        http.setTimeout(1000);
        http.begin(client, "http://" + s.ip + endpoint);
        if (http.GET() == HTTP_CODE_OK) success = true;
        http.end();
    }

    if (!anyEnabled) {
        set_led_status("No stands enabled", TFT_ORANGE);
    } else if (success) {
        set_led_status(actionName + " Applied!", tft.color565(45, 210, 115));
    } else {
        set_led_status("Error: Stand Offline", tft.color565(255, 75, 75));
    }
}

// ==========================================
// CONTROLS POPULATION & DRAWING
// ==========================================
static void load_controls_for_anim(int animIndex)
{
    ledControlCount = 0;
    ctrlPage = 0;

    // 1. Always inject Master Brightness first (1-100% UI -> 0.01-1.00 API)
    ledControls[0] = {CTRL_BRIGHTNESS, "brightness", "Master Brightness", 1, 100, masterBrightness, 0xFFFFFF};
    ledControlCount = 1;

    if (!ledDataFetched || animIndex >= (int)animDoc.size()) return;

    current_anim_id = animDoc[animIndex]["id"].as<String>();
    JsonArray controls = animDoc[animIndex]["controls"].as<JsonArray>();

    for (JsonObject ctrl : controls) {
        if (ledControlCount >= 10) break;

        String type = ctrl["type"].as<String>();
        LedControl &c = ledControls[ledControlCount];
        c.key = ctrl["key"].as<String>();
        c.label = ctrl["label"].as<String>();

        if (type == "slider") {
            c.type = CTRL_SLIDER;
            c.minVal = ctrl["min"].as<int>();
            c.maxVal = ctrl["max"].as<int>();
            c.val = ctrl["default"].as<int>();
            ledControlCount++;
        } else if (type == "color") {
            c.type = CTRL_COLOR;
            c.minVal = 0;
            c.maxVal = 7;
            c.val = 0;
            c.colorHex = colorPresets[0];
            ledControlCount++;
        }
    }
}

static void draw_single_control(int ctrlIdx, int yPos)
{
    uint16_t cardBg  = tft.color565(30, 32, 36);
    uint16_t trackBg = tft.color565(50, 54, 62);
    uint16_t accent  = tft.color565(0, 180, 255);
    const LedControl &c = ledControls[ctrlIdx];

    tft.fillRoundRect(10, yPos, 300, 34, 6, cardBg);

    // Label
    tft.setTextColor(TFT_WHITE, cardBg);
    tft.setTextDatum(ML_DATUM);
    tft.drawString(c.label, 18, yPos + 9, 2);

    if (c.type == CTRL_BRIGHTNESS || c.type == CTRL_SLIDER) {
        // Numeric value on top-right
        tft.setTextColor(accent, cardBg);
        tft.setTextDatum(MR_DATUM);
        String valText = (c.type == CTRL_BRIGHTNESS) ? (String(c.val) + "%") : String(c.val);
        tft.drawString(valText, 302, yPos + 9, 2);

        // Slider Track (x = 18..302, w = 284)
        int trackX = 18, trackY = yPos + 20, trackW = 284, trackH = 8;
        tft.fillRoundRect(trackX, trackY, trackW, trackH, 4, trackBg);

        int range = max(1, c.maxVal - c.minVal);
        int fillW = constrain(((c.val - c.minVal) * trackW) / range, 0, trackW);
        if (fillW > 0) {
            tft.fillRoundRect(trackX, trackY, fillW, trackH, 4, accent);
        }

        // Slider Thumb
        int thumbX = constrain(trackX + fillW, trackX + 5, trackX + trackW - 5);
        tft.fillCircle(thumbX, trackY + 4, 5, TFT_WHITE);
    } else if (c.type == CTRL_COLOR) {
        // 8 Preset Color Swatches
        int swW = 30, swH = 12, gap = 6, startX = 18, swY = yPos + 18;
        for (int i = 0; i < 8; i++) {
            int x = startX + i * (swW + gap);
            tft.fillRoundRect(x, swY, swW, swH, 3, hex24To565(colorPresets[i]));
            if (c.val == i) {
                tft.drawRoundRect(x - 1, swY - 1, swW + 2, swH + 2, 4, TFT_WHITE);
            }
        }
    }
}

// ==========================================
// VIEW 1: MAIN LED CONTROLLER SCREEN
// ==========================================
static void draw_led_screen()
{
    uint16_t bgCol  = tft.color565(18, 18, 18);
    uint16_t btnCol = tft.color565(45, 48, 54);
    uint16_t onCol  = tft.color565(45, 210, 115);
    uint16_t cardBg = tft.color565(30, 32, 36);
    uint16_t barBg  = tft.color565(24, 26, 30);

    tft.fillScreen(bgCol);

    // 1. Shared Header with Compact Gear Icon (opens Stand Settings)
    drawGlobalHeader("LED CTRL", "GEAR");

    // 2. Stand Toggle Strip (y = 40..64)
    if (ledStands.empty()) {
        tft.fillRoundRect(10, 40, 300, 24, 5, cardBg);
        tft.setTextColor(tft.color565(255, 160, 60), cardBg);
        tft.setTextDatum(MC_DATUM);
        tft.drawString("No stands - Tap Gear to add", 160, 52, 2);
    } else {
        int count = min((int)ledStands.size(), 6);
        int gap = 4;
        int pillW = (300 - (gap * (count - 1))) / count;
        for (int i = 0; i < count; i++) {
            int x = 10 + i * (pillW + gap);
            uint16_t bg = ledStands[i].enabled ? onCol : btnCol;
            tft.fillRoundRect(x, 40, pillW, 24, 5, bg);
            tft.setTextColor(ledStands[i].enabled ? TFT_BLACK : TFT_LIGHTGREY, bg);
            tft.setTextDatum(MC_DATUM);
            tft.drawString(ledStands[i].name, x + (pillW / 2), 52, 2);
        }
    }

    // 3. Animation Selector Row (y = 68..94)
    tft.fillRoundRect(10, 68, 36, 26, 6, btnCol);
    tft.setTextColor(TFT_WHITE, btnCol);
    tft.setTextDatum(MC_DATUM);
    tft.drawString("<", 28, 81, 2);

    tft.fillRoundRect(52, 68, 216, 26, 6, cardBg);
    String animTitle = ledDataFetched ? animDoc[currentAnimIdx]["title"].as<String>() : "Tap to Retry Fetch";
    if (animTitle.length() > 20) animTitle = animTitle.substring(0, 19) + ".";
    tft.setTextColor(ledDataFetched ? TFT_CYAN : tft.color565(255, 100, 100), cardBg);
    tft.drawString(animTitle, 160, 81, 2);

    tft.fillRoundRect(274, 68, 36, 26, 6, btnCol);
    tft.setTextColor(TFT_WHITE, btnCol);
    tft.drawString(">", 292, 81, 2);

    // 4. Dynamic Controls (3 per page: y = 99, 136, 173)
    int startIdx = ctrlPage * 3;
    for (int i = 0; i < 3; i++) {
        int cIdx = startIdx + i;
        if (cIdx >= ledControlCount) break;
        draw_single_control(cIdx, 99 + (i * 37));
    }

    // 5. Footer Bar (y = 212..240)
    tft.fillRect(0, 212, 320, 28, barBg);
    tft.drawLine(0, 212, 320, 212, tft.color565(50, 54, 60));

    // Compact HOME button on bottom-left
    tft.fillRoundRect(6, 215, 48, 22, 4, btnCol);
    tft.setTextColor(TFT_WHITE, btnCol);
    tft.setTextDatum(MC_DATUM);
    tft.drawString("HOME", 30, 226, 1);

    int totalPages = max(1, (ledControlCount + 2) / 3);
    if (totalPages > 1) {
        tft.fillRoundRect(242, 215, 70, 22, 4, btnCol);
        tft.setTextColor(TFT_WHITE, btnCol);
        tft.drawString("PG " + String(ctrlPage + 1) + "/" + String(totalPages), 277, 226, 2);
    }

    set_led_status(ledDataFetched ? "Ready" : "Stand Offline",
                   ledDataFetched ? TFT_LIGHTGREY : tft.color565(255, 75, 75));
}

// ==========================================
// VIEW 2: LED STANDS SETTINGS SCREEN
// ==========================================
static void draw_led_settings_screen()
{
    uint16_t bgCol  = tft.color565(18, 18, 18);
    uint16_t cardBg = tft.color565(30, 32, 36);
    uint16_t delCol = tft.color565(200, 50, 50);
    uint16_t addCol = tft.color565(45, 160, 90);
    uint16_t mutCol = tft.color565(140, 145, 155);

    tft.fillScreen(bgCol);
    drawGlobalHeader("LED STANDS", "DONE", addCol);

    if (ledStands.empty()) {
        tft.setTextColor(mutCol, bgCol);
        tft.setTextDatum(MC_DATUM);
        tft.drawString("No LED stands configured", 160, 115, 2);
    } else {
        int count = min((int)ledStands.size(), 5);
        for (int i = 0; i < count; i++) {
            int y = 42 + (i * 31);
            tft.fillRoundRect(10, y, 244, 27, 5, cardBg);
            tft.setTextColor(TFT_CYAN, cardBg);
            tft.setTextDatum(ML_DATUM);
            tft.drawString(ledStands[i].name, 18, y + 13, 2);

            tft.setTextColor(TFT_WHITE, cardBg);
            tft.drawString(ledStands[i].ip, 52, y + 13, 2);

            // Remove button
            tft.fillRoundRect(260, y, 50, 27, 5, delCol);
            tft.setTextColor(TFT_WHITE, delCol);
            tft.setTextDatum(MC_DATUM);
            tft.drawString("DEL", 285, y + 13, 2);
        }
    }

    // Bottom "+ ADD LED STAND" button (max 5 stands)
    bool canAdd = (ledStands.size() < 5);
    uint16_t btnBg = canAdd ? addCol : tft.color565(60, 64, 70);
    tft.fillRoundRect(10, 202, 300, 30, 6, btnBg);
    tft.setTextColor(canAdd ? TFT_WHITE : mutCol, btnBg);
    tft.setTextDatum(MC_DATUM);
    tft.drawString(canAdd ? "+ ADD LED STAND" : "MAX 5 STANDS REACHED", 160, 217, 2);
}

// ==========================================
// VIEW 3: ON-SCREEN IP KEYPAD
// ==========================================
static void draw_led_add_ip_screen()
{
    uint16_t bgCol   = tft.color565(18, 18, 18);
    uint16_t boxBg   = tft.color565(28, 32, 40);
    uint16_t keyBg   = tft.color565(42, 46, 54);
    uint16_t saveCol = tft.color565(45, 160, 90);
    uint16_t delCol  = tft.color565(180, 65, 50);

    tft.fillScreen(bgCol);
    drawGlobalHeader(editingStandIdx >= 0 ? "EDIT STAND IP" : "ADD STAND IP", "BACK");

    // IP Display Box (y = 42..72)
    tft.fillRoundRect(10, 42, 300, 30, 6, boxBg);
    tft.drawRoundRect(10, 42, 300, 30, 6, TFT_CYAN);
    tft.setTextColor(TFT_WHITE, boxBg);
    tft.setTextDatum(MC_DATUM);
    tft.drawString(ipInputBuffer + "_", 160, 57, 2);

    // 3x4 Keypad (y = 78..234)
    const char *keys[12] = {
        "1", "2", "3",
        "4", "5", "6",
        "7", "8", "9",
        ".", "0", "DEL"
    };

    for (int i = 0; i < 12; i++) {
        int col = i % 3;
        int row = i / 3;
        int x = 10 + col * 74;
        int y = 78 + row * 39;
        uint16_t bg = (i == 11) ? delCol : keyBg;

        tft.fillRoundRect(x, y, 68, 34, 6, bg);
        tft.setTextColor(TFT_WHITE, bg);
        tft.setTextDatum(MC_DATUM);
        tft.drawString(keys[i], x + 34, y + 17, 2);
    }

    // Right column: CLEAR & SAVE
    tft.fillRoundRect(234, 78, 76, 73, 6, keyBg);
    tft.setTextColor(TFT_LIGHTGREY, keyBg);
    tft.drawString("CLEAR", 272, 114, 2);

    tft.fillRoundRect(234, 156, 76, 73, 6, saveCol);
    tft.setTextColor(TFT_WHITE, saveCol);
    tft.drawString("SAVE", 272, 192, 2);
}

void reset_led_screen()
{
    ledScreenLoaded = false;
    ledLoadingScreenDrawn = false;
    draggingCtrlIdx = -1;
}

// ==========================================
// MAIN APP LOOP
// ==========================================
void run_led_app()
{
    loadLedStands();

    // Kick off non-blocking fetch on first entry
    if (!ledDataFetched && !ledFetchAttempted && !ledStands.empty()) {
        start_led_fetch();
    }

    // While fetching, animate spinner and keep the header (HOME) responsive
    if (ledFetchInProgress) {
        draw_led_loading_frame();
        updateGlobalHeader();

        int16_t tx, ty;
        if (get_mapped_touch(tx, ty)) {
            HeaderTouchResult hdrRes = handleGlobalHeaderTouch(tx, ty);
            if (hdrRes == HDR_TOUCH_RIGHT_BTN) {
                activeLedView = LED_VIEW_MAIN;
                reset_led_screen();
                currentApp = APP_HOME;
                delay(200);
            } else if (hdrRes == HDR_TOUCH_HANDLED && currentApp != APP_LED_CONTROLLER) {
                reset_led_screen();
            }
        }
        return;
    }

    if (!ledScreenLoaded) {
        if (ledControlCount == 0) {
            load_controls_for_anim(ledDataFetched ? currentAnimIdx : 0);
        }
        if (activeLedView == LED_VIEW_SETTINGS) {
            draw_led_settings_screen();
        } else if (activeLedView == LED_VIEW_ADD_IP) {
            draw_led_add_ip_screen();
        } else {
            draw_led_screen();
        }
        ledScreenLoaded = true;
    }

    updateGlobalHeader();

    int16_t tx, ty;
    bool touched = get_mapped_touch(tx, ty);

    // Handle Slider Release (Main View only)
    if (!touched) {
        if (activeLedView == LED_VIEW_MAIN && draggingCtrlIdx != -1) {
            LedControl &c = ledControls[draggingCtrlIdx];
            if (c.val != lastSentVal) {
                if (c.type == CTRL_BRIGHTNESS)
                    send_stand_get("/api/brightness?val=" + String(c.val / 100.0f, 2), "Brightness");
                else
                    send_stand_get("/api/setting?key=" + c.key + "&val=" + String(c.val), c.key);
                lastSentVal = c.val;
            }
            draggingCtrlIdx = -1;
        }
        return;
    }

    // 1. Shared Header Touches (All Views)
    if (draggingCtrlIdx == -1) {
        HeaderTouchResult hdrRes = handleGlobalHeaderTouch(tx, ty);
        if (hdrRes == HDR_TOUCH_RIGHT_BTN) {
            if (activeLedView == LED_VIEW_MAIN) {
                activeLedView = LED_VIEW_SETTINGS;
                draw_led_settings_screen();
            } else if (activeLedView == LED_VIEW_SETTINGS) {
                activeLedView = LED_VIEW_MAIN;
                draw_led_screen();
            } else if (activeLedView == LED_VIEW_ADD_IP) {
                editingStandIdx = -1;
                activeLedView = LED_VIEW_SETTINGS;
                draw_led_settings_screen();
            }
            delay(200);
            return;
        }
        if (hdrRes == HDR_TOUCH_HANDLED) {
            if (currentApp != APP_LED_CONTROLLER) {
                reset_led_screen();
            }
            return;
        }
    }

    // ==========================================
    // TOUCH: SETTINGS VIEW
    // ==========================================
    if (activeLedView == LED_VIEW_SETTINGS) {
        if (ty >= 42 && ty < 197) {
            int idx = (ty - 42) / 31;
            if (idx >= 0 && idx < (int)ledStands.size()) {
                if (tx >= 258) {
                    // DEL button
                    ledStands.erase(ledStands.begin() + idx);
                    saveLedStands();
                    draw_led_settings_screen();
                } else {
                    // Tap row -> Edit existing stand's IP
                    editingStandIdx = idx;
                    ipInputBuffer = ledStands[idx].ip;
                    activeLedView = LED_VIEW_ADD_IP;
                    draw_led_add_ip_screen();
                }
                delay(200);
                return;
            }
        }
        // "+ ADD LED STAND" button
        if (ty >= 200 && ledStands.size() < 5) {
            editingStandIdx = -1;
            ipInputBuffer = "192.168.1.";
            activeLedView = LED_VIEW_ADD_IP;
            draw_led_add_ip_screen();
            delay(200);
        }
        return;
    }

    // ==========================================
    // TOUCH: ADD / EDIT IP KEYPAD VIEW
    // ==========================================
    if (activeLedView == LED_VIEW_ADD_IP) {
        if (ty < 76) return;

        // Right column: CLEAR / SAVE
        if (tx >= 232) {
            if (ty < 154) {
                ipInputBuffer = "";
                draw_led_add_ip_screen();
            } else {
                if (ipInputBuffer.length() >= 7 && ipInputBuffer.indexOf('.') != -1) {
                    if (editingStandIdx >= 0 && editingStandIdx < (int)ledStands.size()) {
                        ledStands[editingStandIdx].ip = ipInputBuffer;
                    } else {
                        ledStands.push_back({getNextStandName(), ipInputBuffer, true});
                    }
                    editingStandIdx = -1;
                    saveLedStands();
                    if (!ledDataFetched) {
                        start_led_fetch();
                    } else {
                        activeLedView = LED_VIEW_SETTINGS;
                        draw_led_settings_screen();
                    }
                }
            }
            delay(200);
            return;
        }

        // 3x4 Keypad
        int col = (tx - 10) / 74;
        int row = (ty - 78) / 39;
        if (col >= 0 && col < 3 && row >= 0 && row < 4) {
            int idx = row * 3 + col;
            const char *keys[12] = {"1","2","3","4","5","6","7","8","9",".","0","DEL"};
            if (idx == 11) {
                if (ipInputBuffer.length() > 0) ipInputBuffer.remove(ipInputBuffer.length() - 1);
            } else if (ipInputBuffer.length() < 15) {
                ipInputBuffer += keys[idx];
            }
            draw_led_add_ip_screen();
            delay(160);
        }
        return;
    }

    // ==========================================
    // TOUCH: MAIN LED VIEW
    // ==========================================
    // 2. Stand Toggle Strip (y = 39..65)
    if (ty >= 39 && ty <= 65 && draggingCtrlIdx == -1) {
        if (ledStands.empty()) {
            activeLedView = LED_VIEW_SETTINGS;
            draw_led_settings_screen();
            delay(200);
            return;
        }
        int count = min((int)ledStands.size(), 6);
        int pillW = 300 / count;
        int idx = constrain((tx - 10) / pillW, 0, count - 1);
        ledStands[idx].enabled = !ledStands[idx].enabled;
        saveLedStands();
        draw_led_screen();
        delay(200);
        return;
    }

    // 3. Animation Selector Row (y = 67..95)
    if (ty >= 67 && ty <= 95 && draggingCtrlIdx == -1) {
        if (!ledDataFetched) {
            start_led_fetch();
            delay(250);
            return;
        }

        int totalAnims = (int)animDoc.size();
        if (tx <= 50) {
            currentAnimIdx = (currentAnimIdx - 1 + totalAnims) % totalAnims;
            load_controls_for_anim(currentAnimIdx);
            draw_led_screen();
            send_stand_get("/api/anim?name=" + current_anim_id, "Animation");
            delay(200);
            return;
        }
        if (tx >= 270) {
            currentAnimIdx = (currentAnimIdx + 1) % totalAnims;
            load_controls_for_anim(currentAnimIdx);
            draw_led_screen();
            send_stand_get("/api/anim?name=" + current_anim_id, "Animation");
            delay(200);
            return;
        }
    }

    // 4. Dynamic Controls Area (y = 98..210)
    if (ty >= 98 && ty <= 210) {
        int slot = (ty - 99) / 37;
        int cIdx = (ctrlPage * 3) + slot;

        if (slot >= 0 && slot < 3 && cIdx < ledControlCount) {
            LedControl &c = ledControls[cIdx];
            int yPos = 99 + (slot * 37);

            if (c.type == CTRL_BRIGHTNESS || c.type == CTRL_SLIDER) {
                if (draggingCtrlIdx != cIdx) lastSentVal = -1;

                int newVal = map(constrain(tx, 18, 302), 18, 302, c.minVal, c.maxVal);
                if (newVal != c.val) {
                    c.val = newVal;
                    if (c.type == CTRL_BRIGHTNESS) masterBrightness = newVal;
                    draw_single_control(cIdx, yPos);
                }
                draggingCtrlIdx = cIdx;

                if (millis() - last_cmd_time > 200 && c.val != lastSentVal) {
                    if (c.type == CTRL_BRIGHTNESS)
                        send_stand_get("/api/brightness?val=" + String(c.val / 100.0f, 2), "Brightness");
                    else
                        send_stand_get("/api/setting?key=" + c.key + "&val=" + String(c.val), c.key);
                    lastSentVal = c.val;
                    last_cmd_time = millis();
                }
            } else if (c.type == CTRL_COLOR && draggingCtrlIdx == -1) {
                int swatch = (tx - 18) / 36;
                if (swatch >= 0 && swatch < 8) {
                    c.val = swatch;
                    c.colorHex = colorPresets[swatch];
                    draw_single_control(cIdx, yPos);

                    char hexStr[10];
                    sprintf(hexStr, "%%23%06X", c.colorHex & 0xFFFFFF);
                    send_stand_get("/api/setting?key=" + c.key + "&val=" + String(hexStr), c.label);
                    delay(200);
                }
            }
        }
        return;
    }

    // 5. Footer Bar (y >= 212)
    if (ty >= 212 && draggingCtrlIdx == -1) {
        // Bottom-left HOME button
        if (tx <= 56) {
            activeLedView = LED_VIEW_MAIN;
            reset_led_screen();
            currentApp = APP_HOME;
            delay(200);
            return;
        }
        // Bottom-right Page Switcher
        if (tx >= 240) {
            int totalPages = max(1, (ledControlCount + 2) / 3);
            if (totalPages > 1) {
                ctrlPage = (ctrlPage + 1) % totalPages;
                draw_led_screen();
                delay(200);
            }
        }
    }
}

#endif