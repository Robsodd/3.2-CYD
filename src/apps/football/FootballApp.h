#ifndef FOOTBALL_APP_H
#define FOOTBALL_APP_H

#include <WiFi.h>
#include <WiFiClient.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <Preferences.h>
#include <TFT_eSPI.h>
#include "Config.h"
#include "HeaderBar.h"

void draw_football_icon(int cx, int cy, uint16_t col, uint16_t bg) {
    tft.drawCircle(cx, cy, 7, col);
    tft.fillCircle(cx, cy, 2, col);
    tft.drawLine(cx, cy - 7, cx, cy - 2, col);
    tft.drawLine(cx - 6, cy + 3, cx - 2, cy + 1, col);
    tft.drawLine(cx + 6, cy + 3, cx + 2, cy + 1, col);
}

// --- External OS Variables ---
extern TFT_eSPI tft;
extern AppState currentApp;
extern bool get_mapped_touch(int16_t &outX, int16_t &outY);

// --- Football Globals ---
std::vector<LeagueRow> leagueTable;
String currentTeam = "Arsenal";
String currentLeague = "4328";
String leagueTitle = "PREMIER LEAGUE";
String todayDate = "2026-08-26";
String football_status_msg = "Fetching API...";

bool is_football_loaded = false;

void reset_football_screen() {
    is_football_loaded = false;
}

String getLeagueName(String id)
{
    if (id == "4328") return "PREMIER LEAGUE";
    if (id == "4329") return "CHAMPIONSHIP";
    if (id == "4396") return "LEAGUE ONE";
    if (id == "4397") return "LEAGUE TWO";
    if (id == "4590") return "NATIONAL LEAGUE";
    return "LEAGUE TABLE";
}

// --- BOOT INITIALIZATION FUNCTION ---
void init_football_app()
{
    Serial.println("--- Booting Football App ---");

    Preferences preferences;
    preferences.begin("rainbow", false);

    currentTeam = preferences.getString("favTeam", "Southend United");
    currentLeague = preferences.getString("favLeague", "4590"); // National League
    leagueTitle = getLeagueName(currentLeague);

    String lastFetchDate = preferences.getString("fetchDate", "");
    String lastFetchLeague = preferences.getString("fetchLeague", "");

    if (WiFi.status() != WL_CONNECTED)
    {
        football_status_msg = "Error: No Wi-Fi!";
        Serial.println(football_status_msg);
    }

    if (todayDate == lastFetchDate && currentLeague == lastFetchLeague)
    {
        String cachedTable = preferences.getString("tableData", "");
        if (cachedTable != "")
        {
            Serial.println("Football API Skipped. Table loaded from flash cache.");
            JsonDocument cacheDoc;
            deserializeJson(cacheDoc, cachedTable);
            JsonArray arr = cacheDoc.as<JsonArray>();

            leagueTable.clear();
            for (JsonObject obj : arr)
            {
                LeagueRow row;
                row.pos = obj["pos"].as<String>();
                row.name = obj["name"].as<String>();
                row.pts = obj["pts"].as<String>();
                row.highlight = obj["highlight"].as<bool>();
                leagueTable.push_back(row);
            }
            preferences.end();
            football_status_msg = "";
            return;
        }
    }
    preferences.end();

    Serial.println("Contacting TheSportsDB securely...");

    WiFiClientSecure *client = new WiFiClientSecure;

    if (client)
    {
        client->setInsecure();
        HTTPClient http;
        http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
        http.setTimeout(7000);
        http.setUserAgent("Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/124.0.0.0 Safari/537.36");

        String apiUrl = "https://www.thesportsdb.com/api/v1/json/3/lookuptable.php?l=" + currentLeague;
        Serial.print("Connecting to URL: ");
        Serial.println(apiUrl);

        http.begin(*client, apiUrl);
        http.addHeader("Accept", "application/json");

        int httpCode = http.GET();
        Serial.printf("HTTP Code Returned: %d\n", httpCode);

        if (httpCode > 0)
        {
            if (httpCode == HTTP_CODE_OK || httpCode == HTTP_CODE_MOVED_PERMANENTLY)
            {
                String payload = http.getString();
                JsonDocument doc;
                DeserializationError error = deserializeJson(doc, payload);

                if (!error)
                {
                    std::vector<LeagueRow> tempFullTable;
                    int targetIndex = -1;
                    int currentIndex = 0;

                    JsonArray table = doc["table"].as<JsonArray>();
                    String targetTeam = currentTeam;
                    targetTeam.replace("-", " ");
                    targetTeam.toLowerCase();

                    for (JsonObject team : table)
                    {
                        LeagueRow row;
                        row.name = team["strTeam"].as<String>();
                        row.pos = team["intRank"].as<String>();
                        row.pts = team["intPoints"].as<String>();
                        row.highlight = false;

                        String currentTeamLower = row.name;
                        currentTeamLower.toLowerCase();

                        if (currentTeamLower.indexOf(targetTeam) != -1)
                        {
                            row.highlight = true;
                            targetIndex = currentIndex;
                        }
                        tempFullTable.push_back(row);
                        currentIndex++;
                    }

                    int start = 0;
                    int end = min(5, (int)tempFullTable.size());
                    if (targetIndex != -1)
                    {
                        start = max(0, targetIndex - 2);
                        end = min((int)tempFullTable.size(), start + 5);
                        if (end - start < 5 && tempFullTable.size() >= 5)
                        {
                            start = max(0, end - 5);
                        }
                    }

                    leagueTable.clear();
                    JsonDocument saveDoc;
                    JsonArray saveArray = saveDoc.to<JsonArray>();

                    for (int i = start; i < end; i++)
                    {
                        leagueTable.push_back(tempFullTable[i]);
                        JsonObject obj = saveArray.add<JsonObject>();
                        obj["pos"] = tempFullTable[i].pos;
                        obj["name"] = tempFullTable[i].name;
                        obj["pts"] = tempFullTable[i].pts;
                        obj["highlight"] = tempFullTable[i].highlight;
                    }

                    String jsonToSave;
                    serializeJson(saveDoc, jsonToSave);

                    preferences.begin("rainbow", false);
                    preferences.putString("fetchDate", todayDate);
                    preferences.putString("fetchLeague", currentLeague);
                    preferences.putString("tableData", jsonToSave);
                    preferences.end();

                    football_status_msg = "";
                    Serial.println("Success! Table saved to flash.");
                }
                else
                {
                    football_status_msg = "JSON Parse Failed!";
                    Serial.println(football_status_msg);
                }
            }
            else
            {
                football_status_msg = "HTTP Error: " + String(httpCode);
                Serial.println(football_status_msg);
            }
        }
        else
        {
            football_status_msg = "API Timeout/Failed: " + http.errorToString(httpCode);
            Serial.println(football_status_msg);
        }
        http.end();
        delete client;
    }
    else
    {
        football_status_msg = "Client memory error!";
        Serial.println(football_status_msg);
    }
}

void draw_football_screen()
{
    uint16_t bgCol        = tft.color565(18, 18, 18);   // #121212
    uint16_t rowCol       = tft.color565(40, 40, 40);   // #282828
    uint16_t highlightCol = tft.color565(56, 0, 60);    // #38003C

    tft.fillScreen(bgCol);

    // --- Shared Global Header Bar ---
    drawGlobalHeader(leagueTitle.c_str(), "HOME");

    // --- Status Message if Empty ---
    if (leagueTable.empty())
    {
        tft.setTextColor(TFT_LIGHTGREY, bgCol);
        tft.setTextDatum(MC_DATUM);
        tft.drawString(football_status_msg, 160, 130, 2);
        return;
    }

    // --- Table Rows (5 rows fit cleanly in y = 44..234) ---
    int yPos = 44;
    for (int i = 0; i < (int)leagueTable.size() && i < 5; i++)
    {
        uint16_t cardCol = leagueTable[i].highlight ? highlightCol : rowCol;
        tft.fillRoundRect(10, yPos, 300, 34, 6, cardCol);

        int midY = yPos + 17;
        tft.setTextColor(TFT_WHITE, cardCol);

        // Position
        tft.setTextDatum(ML_DATUM);
        tft.drawString(leagueTable[i].pos + ".", 20, midY, 2);

        // Team Name (truncate if long so it never collides with points)
        String teamName = leagueTable[i].name;
        if (teamName.length() > 18) teamName = teamName.substring(0, 17) + ".";
        tft.drawString(teamName, 56, midY, 2);

        // Points
        tft.setTextDatum(MR_DATUM);
        tft.drawString(leagueTable[i].pts, 300, midY, 2);

        yPos += 38;
    }
}

// --- STREAMLINED RUNTIME LOGIC ---
void run_football_app()
{
    if (!is_football_loaded)
    {
        draw_football_screen();
        is_football_loaded = true;
    }

    updateGlobalHeader();

    int16_t tx, ty;
    if (get_mapped_touch(tx, ty))
    {
        HeaderTouchResult hdrRes = handleGlobalHeaderTouch(tx, ty);
        if (hdrRes == HDR_TOUCH_RIGHT_BTN)
        {
            is_football_loaded = false;
            currentApp = APP_HOME;
            delay(200);
            return;
        }
        if (hdrRes == HDR_TOUCH_HANDLED)
        {
            if (currentApp != APP_FOOTBALL) is_football_loaded = false;
            return;
        }
    }
}

#endif