#ifndef WEATHER_APP_H
#define WEATHER_APP_H

#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <Preferences.h>
#include <TFT_eSPI.h>
#include <time.h>
#include <math.h>
#include "Config.h"

extern TFT_eSPI tft;
extern AppState currentApp;
extern bool get_mapped_touch(int16_t &outX, int16_t &outY);

uint32_t lastWeatherFetch = 0;
const uint32_t WEATHER_UPDATE_INTERVAL = 3600000; // 1 hour in milliseconds

std::vector<WeatherLoc> weatherLocations;
WeatherData currentWeatherData;
int currentWeatherIndex = 0;
String weather_status_msg = "Fetching Data...";

// State & Animation Variables
static TFT_eSprite weatherSpr = TFT_eSprite(&tft);
static bool weather_sprite_ready = false;
static bool is_weather_loaded = false;
static uint32_t last_weather_frame = 0;
static uint32_t lastLightningFlash = 0;
static bool isFlashing = false;
static float windmillAngle = 0;

struct Raindrop {
    float x, y, speed;
};
static Raindrop drops[30];

String getWeatherDescription(int code)
{
    switch (code)
    {
    case 0: return "Clear sky";
    case 1: case 2: case 3: return "Partly cloudy";
    case 45: case 48: return "Fog";
    case 51: case 53: case 55: return "Drizzle";
    case 61: case 63: case 65: return "Rain";
    case 71: case 73: case 75: return "Snow";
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
                    currentWeatherData.temp = doc["current"]["temperature_2m"];
                    currentWeatherData.wind = doc["current"]["wind_speed_10m"];
                    currentWeatherData.code = doc["current"]["weather_code"];
                    currentWeatherData.condition = getWeatherDescription(currentWeatherData.code);
                    currentWeatherData.rain = doc["daily"]["precipitation_probability_max"][0];
                    String srRaw = doc["daily"]["sunrise"][0].as<String>();
                    String ssRaw = doc["daily"]["sunset"][0].as<String>();
                    currentWeatherData.sunrise = srRaw.substring(11, 16);
                    currentWeatherData.sunset = ssRaw.substring(11, 16);
                    currentWeatherData.valid = true;
                    weather_status_msg = "";
                    Serial.println("[Weather] JSON Parsed Successfully!");

                    // --- CACHE TO NVRAM ---
                    Preferences prefs;
                    prefs.begin("weather", false);
                    time_t now;
                    time(&now);
                    if (now > 1600000000)
                    {
                        prefs.putUInt("last_fetch", (uint32_t)now);
                    }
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
    prefs.end();

    time_t now;
    time(&now);

    int attempts = 0;
    while (now < 1600000000 && attempts < 10)
    {
        delay(500);
        time(&now);
        attempts++;
    }

    if (now > 1600000000 && last_fetch > 0 && (now - last_fetch < 3600))
    {
        Serial.println("[Weather] Cache is valid (< 1 hour old). Loading from NVRAM.");
        prefs.begin("weather", true);
        currentWeatherData.temp = prefs.getFloat("temp", 0.0);
        currentWeatherData.wind = prefs.getFloat("wind", 0.0);
        currentWeatherData.code = prefs.getInt("code", 0);
        currentWeatherData.rain = prefs.getInt("rain", 0);
        currentWeatherData.sunrise = prefs.getString("sunrise", "--:--");
        currentWeatherData.sunset = prefs.getString("sunset", "--:--");
        currentWeatherData.condition = getWeatherDescription(currentWeatherData.code);
        currentWeatherData.valid = true;
        weather_status_msg = "";
        prefs.end();

        lastWeatherFetch = millis();
    }
    else
    {
        Serial.println("[Weather] Cache expired or missing. Fetching fresh data.");
        fetch_weather_data();
    }
}

// --- DRAW SINGLE ANIMATED FRAME ---
static void draw_weather_frame(bool syncing)
{
    if (!weather_sprite_ready) return;

    bool isThunderstorm = (currentWeatherData.code >= 95);
    bool isRaining = (currentWeatherData.code >= 51 && currentWeatherData.code <= 65) || isThunderstorm;

    // 1. Sky Background
    uint16_t bgCol;
    if (isFlashing)
        bgCol = TFT_WHITE;
    else if (isThunderstorm)
        bgCol = tft.color565(10, 10, 30);
    else if (currentWeatherData.code == 0)
        bgCol = tft.color565(0, 40, 80);
    else
        bgCol = tft.color565(20, 30, 40);

    weatherSpr.fillSprite(bgCol);

    // 2. HOME Button (Top-Right)
    uint16_t btnCol = tft.color565(45, 48, 54);
    weatherSpr.fillRoundRect(255, 4, 60, 28, 6, btnCol);
    weatherSpr.setTextColor(TFT_WHITE, btnCol);
    weatherSpr.setTextDatum(MC_DATUM);
    weatherSpr.drawString("HOME", 285, 18, 2);

    if (syncing)
    {
        weatherSpr.setTextColor(TFT_YELLOW, bgCol);
        weatherSpr.setTextDatum(MR_DATUM);
        weatherSpr.drawString("Syncing...", 245, 18, 2);
    }

    if (!currentWeatherData.valid)
    {
        weatherSpr.setTextColor(TFT_YELLOW, bgCol);
        weatherSpr.setTextDatum(MC_DATUM);
        weatherSpr.drawString(weather_status_msg, 160, 120, 2);
        weatherSpr.pushSprite(0, 0);
        return;
    }

    // 3. Text Data (Left Column)
    weatherSpr.setTextDatum(TL_DATUM);

    weatherSpr.setTextColor(TFT_CYAN, bgCol);
    weatherSpr.drawString(weatherLocations[currentWeatherIndex].name, 14, 16, 4);

    weatherSpr.setTextColor(TFT_WHITE, bgCol);
    weatherSpr.drawString(currentWeatherData.condition, 14, 48, 2);

    weatherSpr.setTextColor(tft.color565(255, 220, 0), bgCol);
    weatherSpr.drawString(String(currentWeatherData.temp, 1) + "C", 14, 74, 6);

    weatherSpr.setTextColor(TFT_LIGHTGREY, bgCol);
    weatherSpr.drawString("Wind: " + String(currentWeatherData.wind, 1) + " km/h", 14, 142, 2);

    uint16_t rainCol = currentWeatherData.rain > 0 ? tft.color565(100, 150, 255) : TFT_LIGHTGREY;
    weatherSpr.setTextColor(rainCol, bgCol);
    weatherSpr.drawString("Rain: " + String(currentWeatherData.rain) + "%", 14, 166, 2);

    weatherSpr.setTextColor(tft.color565(255, 165, 0), bgCol);
    weatherSpr.drawString("Sun:  " + currentWeatherData.sunrise + " - " + currentWeatherData.sunset, 14, 190, 2);

    // 4. Scenery (Sun or Clouds)
    int iconX = 240;
    int iconY = 66;
    if (currentWeatherData.code == 0)
    {
        weatherSpr.fillCircle(iconX, iconY, 22, tft.color565(255, 220, 0));
    }
    else
    {
        uint16_t cloudCol = isThunderstorm ? tft.color565(80, 80, 90) : tft.color565(170, 175, 185);
        weatherSpr.fillRoundRect(iconX - 32, iconY - 6, 64, 26, 12, cloudCol);
        weatherSpr.fillCircle(iconX - 10, iconY - 8, 16, cloudCol);
        weatherSpr.fillCircle(iconX + 12, iconY - 4, 13, cloudCol);
    }

    // 5. Rolling Hill & Windmill Tower
    weatherSpr.fillEllipse(260, 240, 85, 26, tft.color565(22, 68, 36));
    weatherSpr.fillTriangle(254, 160, 266, 160, 272, 222, tft.color565(105, 65, 35));
    weatherSpr.fillTriangle(254, 160, 248, 222, 272, 222, tft.color565(105, 65, 35));

    // 6. Windmill Blades
    int wmX = 260;
    int wmY = 160;
    for (int i = 0; i < 3; i++)
    {
        float rad = windmillAngle + (i * (2.0f * PI / 3.0f));
        float perp = rad + (PI / 2.0f);
        int tipX = wmX + (int)(cos(rad) * 36.0f);
        int tipY = wmY + (int)(sin(rad) * 36.0f);
        int b1X  = wmX + (int)(cos(perp) * 3.0f);
        int b1Y  = wmY + (int)(sin(perp) * 3.0f);
        int b2X  = wmX - (int)(cos(perp) * 3.0f);
        int b2Y  = wmY - (int)(sin(perp) * 3.0f);
        weatherSpr.fillTriangle(b1X, b1Y, b2X, b2Y, tipX, tipY, TFT_WHITE);
    }
    weatherSpr.fillCircle(wmX, wmY, 4, TFT_LIGHTGREY);

    // 7. Raindrops
    if (isRaining)
    {
        uint16_t dropCol = tft.color565(100, 150, 255);
        for (int i = 0; i < 30; i++)
        {
            weatherSpr.fillRect((int)drops[i].x, (int)drops[i].y, 2, (int)(drops[i].speed * 2), dropCol);
        }
    }

    weatherSpr.pushSprite(0, 0);
}

// --- RUNTIME ANIMATION LOOP ---
void run_weather_app()
{
    if (!is_weather_loaded)
    {
        weatherSpr.setColorDepth(8);
        weather_sprite_ready = (weatherSpr.createSprite(320, 240) != nullptr);

        for (int i = 0; i < 30; i++)
        {
            drops[i] = {(float)random(0, 320), (float)random(-240, 0), random(4, 9) / 1.0f};
        }

        windmillAngle = 0;
        isFlashing = false;
        is_weather_loaded = true;
        draw_weather_frame(false);
    }

    // Check HOME button tap (Top-Right)
    int16_t tx, ty;
    if (get_mapped_touch(tx, ty))
    {
        if (tx >= 250 && ty <= 38)
        {
            deinit_weather_app();
            currentApp = APP_HOME;
            delay(200);
            return;
        }
    }

    // Hourly refresh check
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
        bool isThunderstorm = (currentWeatherData.code >= 95);
        if (isThunderstorm)
        {
            if (!isFlashing && random(100) < 2)
            {
                isFlashing = true;
                lastLightningFlash = now;
            }
            if (isFlashing && (now - lastLightningFlash > 100))
            {
                isFlashing = false;
            }
        }

        float rotationSpeed = max(0.05f, currentWeatherData.wind * 0.02f);
        windmillAngle += rotationSpeed;

        bool isRaining = (currentWeatherData.code >= 51 && currentWeatherData.code <= 65) || isThunderstorm;
        if (isRaining)
        {
            float windDrift = currentWeatherData.wind * 0.15f;
            for (int i = 0; i < 30; i++)
            {
                drops[i].y += drops[i].speed;
                drops[i].x += windDrift;
                if (drops[i].y > 240 || drops[i].x > 320)
                {
                    drops[i].y = random(-50, 0);
                    drops[i].x = random(-50, 320);
                }
            }
        }
    }

    draw_weather_frame(false);
}

#endif