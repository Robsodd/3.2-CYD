#ifndef WEATHER_APP_H
#define WEATHER_APP_H

#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <Preferences.h>
#include <TFT_eSPI.h>
#include <time.h>
#include <math.h>
#include <vector>
#include "Config.h"
#include "HeaderBar.h"

extern TFT_eSPI tft;
extern AppState currentApp;
extern bool get_mapped_touch(int16_t &outX, int16_t &outY);

static const int WEATHER_HEADER_H = 37;                    // 0..36 owned by HeaderBar.h
static const int WEATHER_H        = 240 - WEATHER_HEADER_H; // 203px tall

uint32_t lastWeatherFetch = 0;
const uint32_t WEATHER_UPDATE_INTERVAL = 3600000; // 1 hour

std::vector<WeatherLoc> weatherLocations;
WeatherData currentWeatherData;
int currentWeatherIndex = 0;
String weather_status_msg = "Fetching Data...";

// State & Animation Variables
static TFT_eSprite weatherSpr = TFT_eSprite(&tft);
static bool weather_sprite_ready = false;
bool is_weather_loaded = false;
static uint32_t last_weather_frame = 0;
static uint32_t lastLightningFlash = 0;
static bool isFlashing = false;
static float windmillAngle = 0.0f;

void draw_weather_icon(int cx, int cy, uint16_t col, uint16_t bg) {
    tft.fillCircle(cx, cy, 4, col);
    tft.drawLine(cx - 7, cy, cx + 7, cy, col);
    tft.drawLine(cx, cy - 7, cx, cy + 7, col);
    tft.drawLine(cx - 5, cy - 5, cx + 5, cy + 5, col);
    tft.drawLine(cx - 5, cy + 5, cx + 5, cy - 5, col);
}

struct WeatherParticle {
    float x, y, speed, phase;
};
static WeatherParticle particles[28];

String getWeatherDescription(int code)
{
    switch (code)
    {
        case 0: return "Clear Sky";
        case 1: return "Mainly Clear";
        case 2: return "Partly Cloudy";
        case 3: return "Overcast";
        case 45: case 48: return "Foggy";
        case 51: case 53: case 55: return "Drizzle";
        case 61: case 63: case 65: return "Rain";
        case 71: case 73: case 75: return "Snow";
        case 80: case 81: case 82: return "Showers";
        case 95: case 96: case 99: return "Thunderstorm";
        default: return "Unknown";
    }
}

void deinit_weather_app()
{
    if (weather_sprite_ready)
    {
        weatherSpr.deleteSprite();
        weather_sprite_ready = false;
    }
    is_weather_loaded = false;
}

void fetch_weather_data()
{
    Serial.println("[Weather] fetch_weather_data() triggered");
    lastWeatherFetch = millis();

    if (WiFi.status() != WL_CONNECTED)
    {
        weather_status_msg = "Error: No Wi-Fi!";
        Serial.println("[Weather] Error: No Wi-Fi connected!");
        return;
    }

    Serial.println("[Weather] Contacting Open-Meteo securely...");
    WiFiClientSecure *client = new WiFiClientSecure;

    if (client)
    {
        client->setInsecure();
        HTTPClient http;
        http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
        http.setTimeout(7000);

        float lat = weatherLocations[currentWeatherIndex].lat;
        float lon = weatherLocations[currentWeatherIndex].lon;
        String url = "https://api.open-meteo.com/v1/forecast?latitude=" + String(lat, 4) +
                     "&longitude=" + String(lon, 4) +
                     "&current=temperature_2m,weather_code,wind_speed_10m" +
                     "&daily=precipitation_probability_max,sunrise,sunset&timezone=auto&forecast_days=1";

        Serial.println("[Weather] GET URL: " + url);

        http.begin(*client, url);
        int httpCode = http.GET();
        Serial.printf("[Weather] HTTP Response Code: %d\n", httpCode);

        if (httpCode > 0)
        {
            if (httpCode == HTTP_CODE_OK || httpCode == HTTP_CODE_MOVED_PERMANENTLY)
            {
                String payload = http.getString();
                JsonDocument doc;
                DeserializationError error = deserializeJson(doc, payload);

                if (!error)
                {
                    currentWeatherData.temp      = doc["current"]["temperature_2m"];
                    currentWeatherData.wind      = doc["current"]["wind_speed_10m"];
                    currentWeatherData.code      = doc["current"]["weather_code"];
                    currentWeatherData.condition = getWeatherDescription(currentWeatherData.code);
                    currentWeatherData.rain      = doc["daily"]["precipitation_probability_max"][0];

                    String srRaw = doc["daily"]["sunrise"][0].as<String>();
                    String ssRaw = doc["daily"]["sunset"][0].as<String>();
                    currentWeatherData.sunrise = (srRaw.length() >= 16) ? srRaw.substring(11, 16) : "--:--";
                    currentWeatherData.sunset  = (ssRaw.length() >= 16) ? ssRaw.substring(11, 16) : "--:--";
                    currentWeatherData.valid   = true;
                    weather_status_msg         = "";
                    Serial.println("[Weather] JSON Parsed Successfully!");

                    // Cache to NVS
                    Preferences prefs;
                    prefs.begin("weather", false);
                    time_t now;
                    time(&now);
                    if (now > 1600000000) prefs.putUInt("last_fetch", (uint32_t)now);
                    prefs.putFloat("temp", currentWeatherData.temp);
                    prefs.putFloat("wind", currentWeatherData.wind);
                    prefs.putInt("code", currentWeatherData.code);
                    prefs.putInt("rain", currentWeatherData.rain);
                    prefs.putString("sunrise", currentWeatherData.sunrise);
                    prefs.putString("sunset", currentWeatherData.sunset);
                    prefs.end();
                }
                else
                {
                    weather_status_msg = "Weather Parse Failed!";
                    Serial.println("[Weather] JSON Parse Error");
                }
            }
            else
            {
                weather_status_msg = "HTTP Error: " + String(httpCode);
            }
        }
        else
        {
            weather_status_msg = "Weather API Timeout!";
        }
        http.end();
        delete client;
    }
}

// --- BOOT INITIALIZATION FUNCTION ---
void init_weather_app()
{
    Serial.println("\n--- Booting Weather App ---");

    if (weatherLocations.empty())
    {
        weatherLocations.push_back({"London", 51.5074, -0.1278});
    }

    Preferences prefs;
    prefs.begin("weather", true);
    uint32_t last_fetch = prefs.getUInt("last_fetch", 0);
    bool hasCache       = prefs.isKey("temp");
    prefs.end();

    time_t now;
    time(&now);

    // Load cache if fresh (< 1 hr), or if NTP isn't synced yet and we're offline
    bool cacheFresh = (now > 1600000000 && last_fetch > 0 && (now - last_fetch < 3600));
    if (hasCache && (cacheFresh || WiFi.status() != WL_CONNECTED))
    {
        Serial.println("[Weather] Loading cached weather from NVRAM.");
        prefs.begin("weather", true);
        currentWeatherData.temp      = prefs.getFloat("temp", 0.0);
        currentWeatherData.wind      = prefs.getFloat("wind", 0.0);
        currentWeatherData.code      = prefs.getInt("code", 0);
        currentWeatherData.rain      = prefs.getInt("rain", 0);
        currentWeatherData.sunrise   = prefs.getString("sunrise", "--:--");
        currentWeatherData.sunset    = prefs.getString("sunset", "--:--");
        currentWeatherData.condition = getWeatherDescription(currentWeatherData.code);
        currentWeatherData.valid     = true;
        weather_status_msg           = "";
        prefs.end();
        lastWeatherFetch = millis();
    }
    else
    {
        Serial.println("[Weather] Cache expired or missing. Fetching fresh data.");
        fetch_weather_data();
    }
}

// ==========================================
// VISUAL HELPERS (SKY, CLOUDS, TURBINE, CARDS)
// ==========================================
static void drawSkyGradient(int code, bool flashing)
{
    if (flashing) {
        weatherSpr.fillSprite(tft.color565(220, 230, 255));
        return;
    }

    uint16_t bands[5];
    if (code >= 95) { // Thunderstorm
        bands[0] = tft.color565(12, 14, 30);
        bands[1] = tft.color565(18, 22, 46);
        bands[2] = tft.color565(24, 30, 58);
        bands[3] = tft.color565(30, 38, 68);
        bands[4] = tft.color565(20, 26, 48);
    } else if (code == 0 || code == 1) { // Clear / Mainly clear
        bands[0] = tft.color565(10, 48, 110);
        bands[1] = tft.color565(18, 72, 145);
        bands[2] = tft.color565(28, 96, 175);
        bands[3] = tft.color565(42, 120, 195);
        bands[4] = tft.color565(58, 140, 210);
    } else if (code == 45 || code == 48) { // Fog
        bands[0] = tft.color565(48, 56, 66);
        bands[1] = tft.color565(62, 72, 82);
        bands[2] = tft.color565(76, 86, 96);
        bands[3] = tft.color565(88, 98, 108);
        bands[4] = tft.color565(70, 80, 90);
    } else { // Cloudy / Rain / Snow
        bands[0] = tft.color565(18, 28, 46);
        bands[1] = tft.color565(26, 40, 62);
        bands[2] = tft.color565(34, 52, 78);
        bands[3] = tft.color565(42, 62, 90);
        bands[4] = tft.color565(32, 48, 72);
    }

    int bandH = (WEATHER_H + 4) / 5;
    for (int i = 0; i < 5; i++) {
        weatherSpr.fillRect(0, i * bandH, 320, bandH + 1, bands[i]);
    }
}

static void drawFluffyCloud(int cx, int cy, bool storm)
{
    uint16_t shadowCol = storm ? tft.color565(65, 70, 82)   : tft.color565(135, 148, 165);
    uint16_t bodyCol   = storm ? tft.color565(100, 108, 122) : tft.color565(215, 225, 238);

    // Underside shadow
    weatherSpr.fillRoundRect(cx - 34, cy - 2, 68, 22, 10, shadowCol);
    // Main puffs
    weatherSpr.fillCircle(cx - 16, cy - 4, 13, bodyCol);
    weatherSpr.fillCircle(cx + 2,  cy - 10, 17, bodyCol);
    weatherSpr.fillCircle(cx + 18, cy - 3, 12, bodyCol);
    weatherSpr.fillRoundRect(cx - 32, cy - 4, 64, 20, 9, bodyCol);
}

static void drawSun(int cx, int cy, uint32_t t)
{
    uint16_t glowCol = tft.color565(255, 180, 36);
    uint16_t coreCol = tft.color565(255, 235, 72);

    // Slowly rotating sunbeams
    float baseAngle = t * 0.0005f;
    for (int i = 0; i < 8; i++) {
        float a = baseAngle + i * (PI / 4.0f);
        int x1 = cx + (int)(cos(a) * 23.0f);
        int y1 = cy + (int)(sin(a) * 23.0f);
        int x2 = cx + (int)(cos(a) * 30.0f);
        int y2 = cy + (int)(sin(a) * 30.0f);
        weatherSpr.drawLine(x1, y1, x2, y2, glowCol);
    }

    weatherSpr.fillCircle(cx, cy, 20, glowCol);
    weatherSpr.fillCircle(cx, cy, 16, coreCol);
}

static void drawStatCard(int x, int y, int w, int h, const String &label, const String &val, uint16_t accent)
{
    uint16_t cardBg = tft.color565(18, 24, 34);
    uint16_t border = tft.color565(50, 64, 82);

    weatherSpr.fillRoundRect(x, y, w, h, 6, cardBg);
    weatherSpr.drawRoundRect(x, y, w, h, 6, border);
    weatherSpr.fillRoundRect(x + 1, y + 1, 4, h - 2, 2, accent);

    weatherSpr.setTextDatum(TL_DATUM);
    weatherSpr.setTextColor(tft.color565(150, 165, 185), cardBg);
    weatherSpr.drawString(label, x + 10, y + 3, 1);

    weatherSpr.setTextColor(TFT_WHITE, cardBg);
    weatherSpr.drawString(val, x + 10, y + 13, 2);
}

// --- DRAW SINGLE ANIMATED FRAME ---
static void draw_weather_frame(bool syncing)
{
    if (!weather_sprite_ready) return;

    uint32_t now = millis();
    int code = currentWeatherData.code;
    bool isThunderstorm = (code >= 95);
    bool isSnowing      = (code >= 71 && code <= 75);
    bool isFoggy        = (code == 45 || code == 48);
    bool isRaining      = (code >= 51 && code <= 65) || (code >= 80 && code <= 82) || isThunderstorm;

    // 1. Layered Sky Background
    drawSkyGradient(code, isFlashing);

    if (!currentWeatherData.valid)
    {
        weatherSpr.setTextColor(TFT_YELLOW, tft.color565(26, 40, 62));
        weatherSpr.setTextDatum(MC_DATUM);
        weatherSpr.drawString(weather_status_msg, 160, 88, 2);

        weatherSpr.setTextColor(TFT_LIGHTGREY, tft.color565(34, 52, 78));
        weatherSpr.drawString("Tap screen to retry", 160, 116, 2);
        weatherSpr.pushSprite(0, WEATHER_HEADER_H);
        return;
    }

    // 2. Scenery: Sun / Clouds (Top-Right)
    int drift = (int)(sin(now * 0.0007f) * 6.0f);
    int iconX = 250 + drift;
    int iconY = 44;

    if (code == 0 || code == 1) {
        drawSun(254, 42, now);
    } else if (code == 2) {
        drawSun(268, 34, now);
        drawFluffyCloud(iconX - 8, iconY + 6, false);
    } else {
        drawFluffyCloud(iconX, iconY, isThunderstorm);
    }

    // Lightning bolt during flash
    if (isFlashing && isThunderstorm) {
        int lx = iconX;
        int ly = iconY + 14;
        weatherSpr.drawLine(lx,     ly,      lx - 8, ly + 22, TFT_YELLOW);
        weatherSpr.drawLine(lx + 1, ly,      lx - 7, ly + 22, TFT_YELLOW);
        weatherSpr.drawLine(lx - 8, ly + 22, lx + 4, ly + 24, TFT_YELLOW);
        weatherSpr.drawLine(lx + 4, ly + 24, lx - 6, ly + 52, TFT_YELLOW);
        weatherSpr.drawLine(lx + 5, ly + 24, lx - 5, ly + 52, TFT_YELLOW);
    }

    // 3. Layered Rolling Hills & Modern Wind Turbine (Bottom-Right)
    weatherSpr.fillEllipse(215, WEATHER_H + 8, 95, 34, tft.color565(18, 62, 34));  // Back hill
    weatherSpr.fillEllipse(275, WEATHER_H + 6, 85, 28, tft.color565(30, 96, 48));  // Front hill

    int wmX = 262;
    int wmY = 122;
    // Tapered white/silver turbine mast
    weatherSpr.fillTriangle(wmX - 2, wmY, wmX + 2, wmY, wmX + 5, WEATHER_H - 12, tft.color565(200, 210, 220));
    weatherSpr.fillTriangle(wmX - 2, wmY, wmX - 5, WEATHER_H - 12, wmX + 5, WEATHER_H - 12, tft.color565(165, 178, 192));

    // Rotating Turbine Blades
    for (int i = 0; i < 3; i++) {
        float rad  = windmillAngle + (i * (2.0f * PI / 3.0f));
        float perp = rad + (PI / 2.0f);
        int tipX = wmX + (int)(cos(rad) * 34.0f);
        int tipY = wmY + (int)(sin(rad) * 34.0f);
        int b1X  = wmX + (int)(cos(perp) * 2.5f);
        int b1Y  = wmY + (int)(sin(perp) * 2.5f);
        int b2X  = wmX - (int)(cos(perp) * 2.5f);
        int b2Y  = wmY - (int)(sin(perp) * 2.5f);
        weatherSpr.fillTriangle(b1X, b1Y, b2X, b2Y, tipX, tipY, TFT_WHITE);
    }
    weatherSpr.fillCircle(wmX, wmY, 4, tft.color565(220, 228, 238));
    weatherSpr.fillCircle(wmX, wmY, 2, tft.color565(90, 100, 115));

    // 4. Weather Particles (Rain / Snow / Fog)
    if (isRaining) {
        uint16_t dropCol = tft.color565(120, 185, 255);
        int dx = (int)constrain(currentWeatherData.wind * 0.15f, 0.0f, 4.0f);
        for (int i = 0; i < 28; i++) {
            int px = (int)particles[i].x;
            int py = (int)particles[i].y;
            weatherSpr.drawLine(px, py, px + dx, py + (int)(particles[i].speed * 1.6f), dropCol);
        }
    } else if (isSnowing) {
        for (int i = 0; i < 28; i++) {
            int px = (int)(particles[i].x + sin((now * 0.003f) + particles[i].phase) * 4.0f);
            int py = (int)particles[i].y;
            weatherSpr.fillCircle(px, py, 2, TFT_WHITE);
        }
    } else if (isFoggy) {
        uint16_t mistCol = tft.color565(145, 155, 165);
        for (int i = 0; i < 3; i++) {
            int mx = 190 + (int)(sin((now * 0.0008f) + i * 2.0f) * 18.0f);
            int my = 96 + i * 26;
            weatherSpr.fillRoundRect(mx, my, 96, 5, 2, mistCol);
        }
    }

    // 5. Left Column: Location, Condition & Big Temperature
    weatherSpr.setTextDatum(TL_DATUM);

    // Location
    weatherSpr.setTextColor(TFT_CYAN);
    weatherSpr.drawString(weatherLocations[currentWeatherIndex].name, 12, 8, 4);

    // Condition subtitle
    weatherSpr.setTextColor(TFT_WHITE);
    weatherSpr.drawString(currentWeatherData.condition, 14, 34, 2);

    // Large Temperature + drawn degree symbol
    String tempStr = String(currentWeatherData.temp, 1);
    weatherSpr.setTextColor(tft.color565(255, 225, 65));
    int tempW = weatherSpr.drawString(tempStr, 12, 56, 6);
    weatherSpr.drawCircle(12 + tempW + 6, 64, 4, tft.color565(255, 225, 65));
    weatherSpr.drawCircle(12 + tempW + 6, 64, 3, tft.color565(255, 225, 65));
    weatherSpr.drawString("C", 12 + tempW + 13, 58, 4);

    // 6. Compact Stat Cards (Bottom-Left)
    drawStatCard(10, 122, 88, 34, "WIND", String(currentWeatherData.wind, 1) + " km/h", tft.color565(0, 210, 255));

    uint16_t rainAcc = (currentWeatherData.rain > 0) ? tft.color565(80, 150, 255) : tft.color565(120, 130, 145);
    drawStatCard(104, 122, 74, 34, "RAIN", String(currentWeatherData.rain) + "%", rainAcc);

    drawStatCard(10, 162, 168, 34, "SUNRISE / SUNSET",
                 currentWeatherData.sunrise + "  -  " + currentWeatherData.sunset,
                 tft.color565(255, 170, 40));

    // Syncing pill if manually refreshing
    if (syncing) {
        weatherSpr.fillRoundRect(228, 6, 84, 20, 5, tft.color565(30, 36, 46));
        weatherSpr.setTextColor(TFT_YELLOW, tft.color565(30, 36, 46));
        weatherSpr.setTextDatum(MC_DATUM);
        weatherSpr.drawString("Syncing...", 270, 16, 1);
    }

    weatherSpr.pushSprite(0, WEATHER_HEADER_H);
}

// --- RUNTIME ANIMATION LOOP ---
void run_weather_app()
{
    if (!is_weather_loaded)
    {
        tft.fillScreen(TFT_BLACK);
        drawGlobalHeader("", "HOME");

        weatherSpr.setColorDepth(8);
        weather_sprite_ready = (weatherSpr.createSprite(320, WEATHER_H) != nullptr);
        if (!weather_sprite_ready) {
            Serial.printf("[Weather] Sprite alloc failed! FreeHeap=%u\n", ESP.getFreeHeap());
            tft.setTextColor(TFT_ORANGE, TFT_BLACK);
            tft.setTextDatum(MC_DATUM);
            tft.drawString("Low memory for weather sprite", 160, 130, 2);
        }

        for (int i = 0; i < 28; i++)
        {
            particles[i] = {
                (float)random(0, 320),
                (float)random(-WEATHER_H, WEATHER_H),
                random(3, 8) / 1.0f,
                (float)random(0, 628) / 100.0f
            };
        }

        windmillAngle = 0.0f;
        isFlashing = false;
        is_weather_loaded = true;
        draw_weather_frame(false);
    }

    updateGlobalHeader();

    // Handle Shared Header & Tap-to-Refresh
    int16_t tx, ty;
    if (get_mapped_touch(tx, ty))
    {
        HeaderTouchResult hdrRes = handleGlobalHeaderTouch(tx, ty);
        if (hdrRes == HDR_TOUCH_RIGHT_BTN)
        {
            deinit_weather_app();
            currentApp = APP_HOME;
            delay(200);
            return;
        }
        if (hdrRes == HDR_TOUCH_HANDLED)
        {
            if (currentApp != APP_WEATHER) deinit_weather_app();
            return;
        }

        // Tap below header -> force refresh
        if (ty > 38)
        {
            draw_weather_frame(true);
            fetch_weather_data();
            draw_weather_frame(false);
            delay(250);
            return;
        }
    }

    if (!weather_sprite_ready) return;

    // Hourly auto-refresh
    if (millis() - lastWeatherFetch > WEATHER_UPDATE_INTERVAL)
    {
        draw_weather_frame(true);
        fetch_weather_data();
        draw_weather_frame(false);
    }

    // Cap animation at ~30 FPS
    uint32_t now = millis();
    if (now - last_weather_frame < 33) return;
    last_weather_frame = now;

    if (currentWeatherData.valid)
    {
        int code = currentWeatherData.code;
        bool isThunderstorm = (code >= 95);
        bool isSnowing      = (code >= 71 && code <= 75);
        bool isRaining      = (code >= 51 && code <= 65) || (code >= 80 && code <= 82) || isThunderstorm;

        if (isThunderstorm)
        {
            if (!isFlashing && random(100) < 2)
            {
                isFlashing = true;
                lastLightningFlash = now;
            }
            if (isFlashing && (now - lastLightningFlash > 110))
            {
                isFlashing = false;
            }
        }

        float rotationSpeed = max(0.04f, min(0.35f, currentWeatherData.wind * 0.012f));
        windmillAngle += rotationSpeed;

        if (isRaining || isSnowing)
        {
            float windDrift = isSnowing ? 0.3f : (currentWeatherData.wind * 0.12f);
            float speedMult = isSnowing ? 0.35f : 1.0f;
            for (int i = 0; i < 28; i++)
            {
                particles[i].y += particles[i].speed * speedMult;
                particles[i].x += windDrift;
                if (particles[i].y > WEATHER_H || particles[i].x > 320)
                {
                    particles[i].y = random(-40, 0);
                    particles[i].x = random(-40, 320);
                }
            }
        }
    }

    draw_weather_frame(false);
}

#endif