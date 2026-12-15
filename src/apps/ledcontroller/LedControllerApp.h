#ifndef LED_CONTROLLER_APP_H
#define LED_CONTROLLER_APP_H

#include <Arduino.h>
#include <WiFiClient.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <TFT_eSPI.h>
#include "Config.h"

extern TFT_eSPI tft;
extern AppState currentApp;
extern bool get_mapped_touch(int16_t &outX, int16_t &outY);

const char *stand1_ip = "192.168.1.96";  // Left Tower
const char *stand2_ip = "192.168.1.104"; // Right Tower

static bool ledScreenLoaded = false;
static bool ledDataFetched = false;
static JsonDocument animDoc;

static bool stand1Enabled = true;
static bool stand2Enabled = true;
static int currentAnimIdx = 0;
static int ctrlPage = 0;
static String current_anim_id = "";
static uint32_t last_cmd_time = 0;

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

// --- Status Bar Feedback (Bottom of Screen) ---
static void set_led_status(const String &msg, uint16_t color565 = TFT_LIGHTGREY)
{
    uint16_t barBg = tft.color565(24, 26, 30);
    tft.fillRect(0, 214, 235, 26, barBg);
    tft.setTextColor(color565, barBg);
    tft.setTextDatum(ML_DATUM);
    tft.drawString(msg, 10, 227, 2);
}

// --- BOOT SEQUENCE FUNCTION ---
void init_led_app()
{
    Serial.println("[LED App] Fetching animations JSON during boot...");
    WiFiClient client;
    HTTPClient http;
    http.setTimeout(4000);
    http.begin(client, String("http://") + stand1_ip + "/animations.json");

    int httpCode = http.GET();

    if (httpCode > 0 && httpCode == HTTP_CODE_OK)
    {
        String payload = http.getString();
        DeserializationError err = deserializeJson(animDoc, payload);
        ledDataFetched = (!err && animDoc.is<JsonArray>() && animDoc.size() > 0);
        Serial.println(ledDataFetched ? "[LED App] JSON cached successfully!" : "[LED App] JSON parse error!");
    }
    else
    {
        ledDataFetched = false;
        Serial.printf("[LED App] Boot fetch failed: %d\n", httpCode);
    }
    http.end();
}

// --- HTTP Command Sender ---
static void send_stand_get(const String &endpoint, const String &actionName)
{
    set_led_status("Sending " + actionName + "...", TFT_YELLOW);

    WiFiClient client;
    bool success = false;

    if (stand1Enabled)
    {
        HTTPClient http;
        http.setTimeout(1000);
        http.begin(client, String("http://") + stand1_ip + endpoint);
        if (http.GET() == HTTP_CODE_OK) success = true;
        http.end();
    }
    if (stand2Enabled)
    {
        HTTPClient http;
        http.setTimeout(1000);
        http.begin(client, String("http://") + stand2_ip + endpoint);
        if (http.GET() == HTTP_CODE_OK) success = true;
        http.end();
    }

    if (success)
    {
        set_led_status(actionName + " Applied!", tft.color565(45, 210, 115));
    }
    else
    {
        set_led_status("Error: Tower Offline", tft.color565(255, 75, 75));
    }
}

// --- Populate Controls Array for Selected Animation ---
static void load_controls_for_anim(int animIndex)
{
    ledControlCount = 0;
    ctrlPage = 0;

    // 1. Always inject Master Brightness first
    ledControls[0] = {CTRL_BRIGHTNESS, "brightness", "Master Brightness", 0, 255, 200, 0xFFFFFF};
    ledControlCount = 1;

    if (!ledDataFetched || animIndex >= (int)animDoc.size()) return;

    current_anim_id = animDoc[animIndex]["id"].as<String>();
    JsonArray controls = animDoc[animIndex]["controls"].as<JsonArray>();

    for (JsonObject ctrl : controls)
    {
        if (ledControlCount >= 10) break;

        String type = ctrl["type"].as<String>();
        LedControl &c = ledControls[ledControlCount];
        c.key = ctrl["key"].as<String>();
        c.label = ctrl["label"].as<String>();

        if (type == "slider")
        {
            c.type = CTRL_SLIDER;
            c.minVal = ctrl["min"].as<int>();
            c.maxVal = ctrl["max"].as<int>();
            c.val = ctrl["default"].as<int>();
            ledControlCount++;
        }
        else if (type == "color")
        {
            c.type = CTRL_COLOR;
            c.minVal = 0;
            c.maxVal = 7;
            c.val = 0;
            c.colorHex = colorPresets[0];
            ledControlCount++;
        }
    }
}

// --- Draw Individual Control Card (yPos = 80, 124, or 168) ---
static void draw_single_control(int ctrlIdx, int yPos)
{
    uint16_t cardBg   = tft.color565(30, 32, 36);
    uint16_t trackBg  = tft.color565(50, 54, 62);
    uint16_t accent   = tft.color565(0, 180, 255);
    const LedControl &c = ledControls[ctrlIdx];

    tft.fillRoundRect(10, yPos, 300, 40, 6, cardBg);

    // Label
    tft.setTextColor(TFT_WHITE, cardBg);
    tft.setTextDatum(ML_DATUM);
    tft.drawString(c.label, 18, yPos + 10, 2);

    if (c.type == CTRL_BRIGHTNESS || c.type == CTRL_SLIDER)
    {
        // Numeric value on top-right
        tft.setTextColor(accent, cardBg);
        tft.setTextDatum(MR_DATUM);
        tft.drawString(String(c.val), 302, yPos + 10, 2);

        // Slider Track (x = 18..302, w = 284)
        int trackX = 18, trackY = yPos + 23, trackW = 284, trackH = 10;
        tft.fillRoundRect(trackX, trackY, trackW, trackH, 4, trackBg);

        int range = max(1, c.maxVal - c.minVal);
        int fillW = constrain(((c.val - c.minVal) * trackW) / range, 0, trackW);
        if (fillW > 0)
        {
            tft.fillRoundRect(trackX, trackY, fillW, trackH, 4, accent);
        }

        // Slider Thumb
        int thumbX = constrain(trackX + fillW, trackX + 5, trackX + trackW - 5);
        tft.fillCircle(thumbX, trackY + 5, 6, TFT_WHITE);
    }
    else if (c.type == CTRL_COLOR)
    {
        // 8 Preset Color Swatches
        int swW = 30, swH = 15, gap = 6, startX = 18, swY = yPos + 20;
        for (int i = 0; i < 8; i++)
        {
            int x = startX + i * (swW + gap);
            tft.fillRoundRect(x, swY, swW, swH, 3, hex24To565(colorPresets[i]));
            if (c.val == i)
            {
                tft.drawRoundRect(x - 1, swY - 1, swW + 2, swH + 2, 4, TFT_WHITE);
            }
        }
    }
}

// --- Draw Full Screen ---
static void draw_led_screen()
{
    uint16_t bgCol    = tft.color565(18, 18, 18);
    uint16_t btnCol   = tft.color565(45, 45, 45);
    uint16_t onCol    = tft.color565(45, 210, 115);
    uint16_t cardBg   = tft.color565(30, 32, 36);
    uint16_t barBg    = tft.color565(24, 26, 30);

    tft.fillScreen(bgCol);

    // --- Header Bar ---
    tft.setTextColor(TFT_WHITE, bgCol);
    tft.setTextDatum(ML_DATUM);
    tft.drawString("LED CTRL", 10, 18, 2);

    // S1 Toggle (x = 120..168, y = 4..32)
    tft.fillRoundRect(120, 4, 48, 28, 6, stand1Enabled ? onCol : btnCol);
    tft.setTextColor(stand1Enabled ? TFT_BLACK : TFT_LIGHTGREY, stand1Enabled ? onCol : btnCol);
    tft.setTextDatum(MC_DATUM);
    tft.drawString("S1", 144, 18, 2);

    // S2 Toggle (x = 174..222, y = 4..32)
    tft.fillRoundRect(174, 4, 48, 28, 6, stand2Enabled ? onCol : btnCol);
    tft.setTextColor(stand2Enabled ? TFT_BLACK : TFT_LIGHTGREY, stand2Enabled ? onCol : btnCol);
    tft.drawString("S2", 198, 18, 2);

    // HOME Button (Top-Right: x = 255..315, y = 4..32)
    tft.fillRoundRect(255, 4, 60, 28, 6, btnCol);
    tft.setTextColor(TFT_WHITE, btnCol);
    tft.drawString("HOME", 285, 18, 2);

    tft.drawLine(0, 36, 320, 36, tft.color565(55, 55, 55));

    // --- Animation Selector Row (y = 42..72) ---
    tft.fillRoundRect(10, 42, 36, 30, 6, btnCol);
    tft.setTextColor(TFT_WHITE, btnCol);
    tft.drawString("<", 28, 57, 2);

    tft.fillRoundRect(52, 42, 216, 30, 6, cardBg);
    String animTitle = ledDataFetched ? animDoc[currentAnimIdx]["title"].as<String>() : "Tap to Retry Fetch";
    if (animTitle.length() > 20) animTitle = animTitle.substring(0, 19) + ".";
    tft.setTextColor(ledDataFetched ? TFT_CYAN : tft.color565(255, 100, 100), cardBg);
    tft.drawString(animTitle, 160, 57, 2);

    tft.fillRoundRect(274, 42, 36, 30, 6, btnCol);
    tft.setTextColor(TFT_WHITE, btnCol);
    tft.drawString(">", 292, 57, 2);

    // --- Dynamic Controls (3 per page) ---
    int startIdx = ctrlPage * 3;
    for (int i = 0; i < 3; i++)
    {
        int cIdx = startIdx + i;
        if (cIdx >= ledControlCount) break;
        draw_single_control(cIdx, 80 + (i * 44));
    }

    // --- Footer Status Bar (y = 212..240) ---
    tft.fillRect(0, 212, 320, 28, barBg);
    tft.drawLine(0, 212, 320, 212, tft.color565(50, 54, 60));

    int totalPages = max(1, (ledControlCount + 2) / 3);
    if (totalPages > 1)
    {
        tft.fillRoundRect(242, 215, 70, 22, 4, btnCol);
        tft.setTextColor(TFT_WHITE, btnCol);
        tft.setTextDatum(MC_DATUM);
        tft.drawString("PG " + String(ctrlPage + 1) + "/" + String(totalPages), 277, 226, 2);
    }

    set_led_status(ledDataFetched ? "Ready" : "Network Error",
                   ledDataFetched ? TFT_LIGHTGREY : tft.color565(255, 75, 75));
}

// --- Main App Loop ---
void run_led_app()
{
    if (!ledScreenLoaded)
    {
        if (ledDataFetched)
        {
            load_controls_for_anim(currentAnimIdx);
        }
        else
        {
            load_controls_for_anim(0); // Still loads Master Brightness
        }
        draw_led_screen();
        ledScreenLoaded = true;
    }

    int16_t tx, ty;
    bool touched = get_mapped_touch(tx, ty);

    // Handle Slider Release (send final value if it changed since last throttled send)
    if (!touched)
    {
        if (draggingCtrlIdx != -1)
        {
            LedControl &c = ledControls[draggingCtrlIdx];
            if (c.val != lastSentVal)
            {
                if (c.type == CTRL_BRIGHTNESS)
                    send_stand_get("/api/brightness?val=" + String(c.val), "Brightness");
                else
                    send_stand_get("/api/setting?key=" + c.key + "&val=" + String(c.val), c.key);
                lastSentVal = c.val;
            }
            draggingCtrlIdx = -1;
        }
        return;
    }

    // 1. Header Touches (y <= 38)
    if (ty <= 38 && draggingCtrlIdx == -1)
    {
        if (tx >= 250)
        {
            ledScreenLoaded = false;
            currentApp = APP_HOME;
            delay(200);
            return;
        }
        if (tx >= 118 && tx <= 170)
        {
            stand1Enabled = !stand1Enabled;
            draw_led_screen();
            delay(200);
            return;
        }
        if (tx >= 172 && tx <= 225)
        {
            stand2Enabled = !stand2Enabled;
            draw_led_screen();
            delay(200);
            return;
        }
    }

    // 2. Animation Selector Row (y = 40..74)
    if (ty >= 40 && ty <= 74 && draggingCtrlIdx == -1)
    {
        if (!ledDataFetched)
        {
            set_led_status("Retrying...", TFT_YELLOW);
            init_led_app();
            if (ledDataFetched) load_controls_for_anim(0);
            draw_led_screen();
            delay(250);
            return;
        }

        int totalAnims = (int)animDoc.size();
        if (tx <= 50)
        {
            currentAnimIdx = (currentAnimIdx - 1 + totalAnims) % totalAnims;
            load_controls_for_anim(currentAnimIdx);
            draw_led_screen();
            send_stand_get("/api/anim?name=" + current_anim_id, "Animation");
            delay(200);
            return;
        }
        if (tx >= 270)
        {
            currentAnimIdx = (currentAnimIdx + 1) % totalAnims;
            load_controls_for_anim(currentAnimIdx);
            draw_led_screen();
            send_stand_get("/api/anim?name=" + current_anim_id, "Animation");
            delay(200);
            return;
        }
    }

    // 3. Dynamic Controls Area (y = 78..210)
    if (ty >= 78 && ty <= 210)
    {
        int slot = (ty - 80) / 44;
        int cIdx = (ctrlPage * 3) + slot;

        if (slot >= 0 && slot < 3 && cIdx < ledControlCount)
        {
            LedControl &c = ledControls[cIdx];
            int yPos = 80 + (slot * 44);

            if (c.type == CTRL_BRIGHTNESS || c.type == CTRL_SLIDER)
            {
                int newVal = map(constrain(tx, 18, 302), 18, 302, c.minVal, c.maxVal);
                if (newVal != c.val)
                {
                    c.val = newVal;
                    draw_single_control(cIdx, yPos);
                }
                draggingCtrlIdx = cIdx;

                if (millis() - last_cmd_time > 200 && c.val != lastSentVal)
                {
                    if (c.type == CTRL_BRIGHTNESS)
                        send_stand_get("/api/brightness?val=" + String(c.val), "Brightness");
                    else
                        send_stand_get("/api/setting?key=" + c.key + "&val=" + String(c.val), c.key);
                    lastSentVal = c.val;
                    last_cmd_time = millis();
                }
            }
            else if (c.type == CTRL_COLOR && draggingCtrlIdx == -1)
            {
                int swatch = (tx - 18) / 36;
                if (swatch >= 0 && swatch < 8)
                {
                    c.val = swatch;
                    c.colorHex = colorPresets[swatch];
                    draw_single_control(cIdx, yPos);

                    char hexStr[10];
                    sprintf(hexStr, "%%23%06X", c.colorHex & 0xFFFFFF);
                    send_stand_get("/api/setting?key=color&val=" + String(hexStr), "Color");
                    delay(200);
                }
            }
        }
    }

    // 4. Footer Page Switcher (y >= 212, x >= 240)
    if (ty >= 212 && tx >= 240 && draggingCtrlIdx == -1)
    {
        int totalPages = max(1, (ledControlCount + 2) / 3);
        if (totalPages > 1)
        {
            ctrlPage = (ctrlPage + 1) % totalPages;
            draw_led_screen();
            delay(200);
        }
    }
}

#endif