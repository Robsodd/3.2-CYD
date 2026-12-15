#ifndef WEATHER_APP_H
#define WEATHER_APP_H

#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <Preferences.h>
#include <time.h>
#include <math.h>
#include <lvgl.h>
#include "Config.h"
#include "ui.h"

extern AppState currentApp;

uint32_t lastWeatherFetch = 0;
const uint32_t WEATHER_UPDATE_INTERVAL = 3600000; // 1 hour in milliseconds

std::vector<WeatherLoc> weatherLocations;
WeatherData currentWeatherData;
int currentWeatherIndex = 0;
String weather_status_msg = "Fetching Data...";

// State & Animation Variables
bool is_weather_loaded = false;
lv_obj_t *weather_screen = NULL;
uint32_t lastLightningFlash = 0;
bool isFlashing = false;
float windmillAngle = 0;

// LVGL Graphic Objects
lv_obj_t *obj_raindrops[30];
lv_obj_t *obj_blades[3];
lv_point_t blade_points[3][2]; 
struct Raindrop
{
    float x, y, speed;
};
Raindrop drops[30];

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

void fetch_weather_data()
{
    Serial.println("[Weather] fetch_weather_data() triggered");
    
    // Always reset the timer immediately. If this fetch fails, we don't want 
    // it getting stuck in a rapid-fire loop spamming the Open-Meteo server.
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
                Serial.printf("[Weather] Payload received. Length: %d bytes\n", payload.length());
                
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
                    if (now > 1600000000) {
                        prefs.putUInt("last_fetch", (uint32_t)now);
                        Serial.println("[Weather] Saved new timestamp to NVRAM cache.");
                    } else {
                        Serial.println("[Weather] Warning: NTP time invalid, cache timestamp not updated.");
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
                    Serial.print("[Weather] JSON Parse Error: ");
                    Serial.println(error.c_str());
                }
            }
            else
            {
                weather_status_msg = "HTTP Error: " + String(httpCode);
                Serial.println("[Weather] HTTP Error Payload: " + http.getString());
            }
        }
        else
        {
            weather_status_msg = "Weather API Timeout!";
            Serial.printf("[Weather] HTTP Connection Error: %s\n", http.errorToString(httpCode).c_str());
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

    Serial.printf("[Weather] NVRAM last_fetch timestamp: %u\n", last_fetch);

    time_t now;
    time(&now);

    // Wait up to 5 seconds for NTP to sync if it hasn't already
    int attempts = 0;
    Serial.print("[Weather] Waiting for NTP time sync");
    while (now < 1600000000 && attempts < 10)
    {
        delay(500);
        Serial.print(".");
        time(&now);
        attempts++;
    }
    Serial.println();
    Serial.printf("[Weather] Current Epoch Time: %ld\n", (long)now);

    // 3600 seconds = 1 hour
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

// --- LVGL SCREEN GENERATOR ---
void build_weather_screen()
{
    // Serial.println("[Weather] build_weather_screen() triggered");
    if (weather_screen == NULL)
    {
        weather_screen = lv_obj_create(NULL);
    }
    else
    {
        lv_obj_clean(weather_screen);
    }

    bool isThunderstorm = (currentWeatherData.code >= 95);
    bool isRaining = (currentWeatherData.code >= 51 && currentWeatherData.code <= 65) || isThunderstorm;

    // Set Background Color
    if (isThunderstorm)
    {
        lv_obj_set_style_bg_color(weather_screen, lv_color_hex(0x0A0A1E), 0);
    }
    else if (currentWeatherData.code == 0)
    {
        lv_obj_set_style_bg_color(weather_screen, lv_color_hex(0x002850), 0); 
    }
    else
    {
        lv_obj_set_style_bg_color(weather_screen, lv_color_hex(0x141E28), 0); 
    }

    if (!currentWeatherData.valid)
    {
        lv_obj_t *loading = lv_label_create(weather_screen);
        lv_label_set_text(loading, weather_status_msg.c_str());
        lv_obj_set_style_text_color(loading, lv_color_hex(0xFFDD00), 0);
        lv_obj_align(loading, LV_ALIGN_CENTER, 0, 0);
    }
    else
    {
        // --- TEXT DATA ---
        lv_obj_t *lbl_loc = lv_label_create(weather_screen);
        lv_label_set_text(lbl_loc, weatherLocations[currentWeatherIndex].name.c_str());
        lv_obj_set_style_text_font(lbl_loc, &lv_font_montserrat_24, 0);
        lv_obj_set_style_text_color(lbl_loc, lv_color_hex(0x00FFFF), 0);
        lv_obj_align(lbl_loc, LV_ALIGN_TOP_LEFT, 15, 40);

        lv_obj_t *lbl_cond = lv_label_create(weather_screen);
        lv_label_set_text(lbl_cond, currentWeatherData.condition.c_str());
        lv_obj_set_style_text_color(lbl_cond, lv_color_hex(0xFFFFFF), 0);
        lv_obj_align(lbl_cond, LV_ALIGN_TOP_LEFT, 15, 70);

        // --- UPDATED TEMPERATURE ---
        lv_obj_t *lbl_temp = lv_label_create(weather_screen);
        lv_label_set_text_fmt(lbl_temp, "%sC", String(currentWeatherData.temp, 1).c_str());
        lv_obj_set_style_text_font(lbl_temp, &lv_font_montserrat_36, 0);
        lv_obj_set_style_text_color(lbl_temp, lv_color_hex(0xFFDD00), 0);
        lv_obj_align(lbl_temp, LV_ALIGN_TOP_LEFT, 15, 95);

        // --- UPDATED WIND ---
        lv_obj_t *lbl_wind = lv_label_create(weather_screen);
        lv_label_set_text_fmt(lbl_wind, "Wind: %s", String(currentWeatherData.wind, 1).c_str());
        lv_obj_set_style_text_color(lbl_wind, lv_color_hex(0xAAAAAA), 0);
        lv_obj_align(lbl_wind, LV_ALIGN_TOP_LEFT, 15, 145);

        lv_obj_t *lbl_rain = lv_label_create(weather_screen);
        lv_label_set_text_fmt(lbl_rain, "Rain: %d%%", currentWeatherData.rain);
        lv_obj_set_style_text_color(lbl_rain, currentWeatherData.rain > 0 ? lv_color_hex(0x6496FF) : lv_color_hex(0xAAAAAA), 0);
        lv_obj_align(lbl_rain, LV_ALIGN_TOP_LEFT, 15, 165);

        lv_obj_t *lbl_sun = lv_label_create(weather_screen);
        lv_label_set_text_fmt(lbl_sun, "%s - %s", currentWeatherData.sunrise.c_str(), currentWeatherData.sunset.c_str());
        lv_obj_set_style_text_color(lbl_sun, lv_color_hex(0xFFA500), 0);
        lv_obj_align(lbl_sun, LV_ALIGN_TOP_LEFT, 15, 185);

        // --- SCENERY ---
        int iconX = 220;
        int iconY = 50;
        if (currentWeatherData.code == 0)
        {
            lv_obj_t *sun = lv_obj_create(weather_screen);
            lv_obj_set_size(sun, 40, 40);
            lv_obj_set_style_radius(sun, LV_RADIUS_CIRCLE, 0);
            lv_obj_set_style_bg_color(sun, lv_color_hex(0xFFDD00), 0);
            lv_obj_set_style_border_width(sun, 0, 0);
            lv_obj_set_pos(sun, iconX, iconY);
        }
        else
        {
            uint32_t cloudColor = isThunderstorm ? 0x50505A : 0xAAAAAA;
            lv_obj_t *cloud1 = lv_obj_create(weather_screen);
            lv_obj_set_size(cloud1, 60, 30);
            lv_obj_set_style_radius(cloud1, 15, 0);
            lv_obj_set_style_bg_color(cloud1, lv_color_hex(cloudColor), 0);
            lv_obj_set_style_border_width(cloud1, 0, 0);
            lv_obj_set_pos(cloud1, iconX - 15, iconY);

            lv_obj_t *cloud2 = lv_obj_create(weather_screen);
            lv_obj_set_size(cloud2, 40, 40);
            lv_obj_set_style_radius(cloud2, LV_RADIUS_CIRCLE, 0);
            lv_obj_set_style_bg_color(cloud2, lv_color_hex(cloudColor), 0);
            lv_obj_set_style_border_width(cloud2, 0, 0);
            lv_obj_set_pos(cloud2, iconX, iconY - 15);
        }

        // --- WINDMILL TOWER ---
        lv_obj_t *tower = lv_obj_create(weather_screen);
        lv_obj_set_size(tower, 20, 60);
        lv_obj_set_style_bg_color(tower, lv_color_hex(0x643C1E), 0);
        lv_obj_set_style_border_width(tower, 0, 0);
        lv_obj_set_style_radius(tower, 5, 0);
        lv_obj_set_pos(tower, 250, 160);

        // --- WINDMILL BLADES ---
        static lv_style_t style_line;
        lv_style_init(&style_line);
        lv_style_set_line_width(&style_line, 4);
        lv_style_set_line_color(&style_line, lv_color_hex(0xFFFFFF));
        lv_style_set_line_rounded(&style_line, true);

        for (int i = 0; i < 3; i++)
        {
            obj_blades[i] = lv_line_create(weather_screen);
            lv_obj_add_style(obj_blades[i], &style_line, 0);
        }

        // --- RAINDROPS ---
        if (isRaining)
        {
            for (int i = 0; i < 30; i++)
            {
                drops[i] = {(float)random(0, 320), (float)random(-240, 0), random(4, 9) / 1.0f};
                obj_raindrops[i] = lv_obj_create(weather_screen);
                lv_obj_set_size(obj_raindrops[i], 2, drops[i].speed * 2);
                lv_obj_set_style_bg_color(obj_raindrops[i], lv_color_hex(0x6496FF), 0);
                lv_obj_set_style_border_width(obj_raindrops[i], 0, 0);
            }
        }
        else
        {
            for (int i = 0; i < 30; i++)
                obj_raindrops[i] = NULL;
        }
    }
}

// --- RUNTIME ANIMATION LOOP ---
void run_weather_app()
{
    //Serial.println("[Weather] run_weather_app() triggered");
    if (!is_weather_loaded)
    {
        build_weather_screen();
        lv_disp_load_scr(weather_screen);
        is_weather_loaded = true;
        windmillAngle = 0;
    }

    if (millis() - lastWeatherFetch > WEATHER_UPDATE_INTERVAL)
    {
        lv_obj_t *sync_label = lv_label_create(weather_screen);
        lv_label_set_text(sync_label, "Syncing...");
        lv_obj_set_style_text_color(sync_label, lv_color_hex(0xFFDD00), 0);
        lv_obj_align(sync_label, LV_ALIGN_TOP_RIGHT, -15, 15);

        lv_timer_handler();

        fetch_weather_data();

        build_weather_screen();
        lv_disp_load_scr(weather_screen);
    }

    if (currentWeatherData.valid)
    {
        bool isThunderstorm = (currentWeatherData.code >= 95);
        if (isThunderstorm)
        {
            if (random(100) < 2)
            {
                isFlashing = true;
                lastLightningFlash = millis();
                lv_obj_set_style_bg_color(weather_screen, lv_color_hex(0xFFFFFF), 0); 
            }
            if (isFlashing && (millis() - lastLightningFlash > 100))
            {
                isFlashing = false;
                lv_obj_set_style_bg_color(weather_screen, lv_color_hex(0x0A0A1E), 0); 
            }
        }

        float rotationSpeed = currentWeatherData.wind * 0.02;
        if (rotationSpeed < 0.05)
            rotationSpeed = 0.05;
        windmillAngle += rotationSpeed;

        int wmX = 260; 
        int wmY = 160; 

        for (int i = 0; i < 3; i++)
        {
            float rad = windmillAngle + (i * (2 * PI / 3));
            blade_points[i][0] = {(lv_coord_t)wmX, (lv_coord_t)wmY};
            blade_points[i][1] = {(lv_coord_t)(wmX + cos(rad) * 35), (lv_coord_t)(wmY + sin(rad) * 35)};
            lv_line_set_points(obj_blades[i], blade_points[i], 2);
        }

        bool isRaining = (currentWeatherData.code >= 51 && currentWeatherData.code <= 65) || isThunderstorm;
        if (isRaining)
        {
            float windDrift = currentWeatherData.wind * 0.15;
            for (int i = 0; i < 30; i++)
            {
                if (obj_raindrops[i] != NULL)
                {
                    drops[i].y += drops[i].speed;
                    drops[i].x += windDrift;
                    if (drops[i].y > 240 || drops[i].x > 320)
                    {
                        drops[i].y = random(-50, 0);
                        drops[i].x = random(-50, 320);
                    }
                    lv_obj_set_pos(obj_raindrops[i], drops[i].x, drops[i].y);
                }
            }
        }
    }
}

#endif