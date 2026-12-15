#pragma once
#include <Arduino.h>
#include <TFT_eSPI.h>
#include "Audio.h"
#include "Config.h"

// Pull variables from main.cpp
extern TFT_eSPI tft;
extern AppState currentApp;
extern Audio *audio;
extern bool isPlayingRadio;
extern bool isScreenSleeping;
extern bool pendingRadioStart;
extern bool get_mapped_touch(int16_t &outX, int16_t &outY);

bool radio_initialized = false;

void draw_radio_icon(int cx, int cy, uint16_t col, uint16_t bg) {
    tft.fillCircle(cx, cy + 4, 2, col);
    tft.drawCircle(cx, cy + 4, 5, col);
    tft.drawCircle(cx, cy + 4, 8, col);
    tft.fillRect(cx - 9, cy + 5, 19, 6, bg); // Mask bottom half into signal arcs
}

static void draw_radio_screen()
{
    uint16_t bgCol   = tft.color565(18, 18, 18);   // #121212
    uint16_t cardBg  = tft.color565(30, 32, 36);
    uint16_t btnCol  = tft.color565(45, 45, 45);
    uint16_t playCol = tft.color565(0, 140, 220);
    uint16_t mutCol  = tft.color565(145, 150, 160);

    tft.fillScreen(bgCol);

    // --- Header Bar ---
    tft.setTextColor(TFT_WHITE, bgCol);
    tft.setTextDatum(ML_DATUM);
    tft.drawString("INTERNET RADIO", 10, 18, 2);

    // --- Home Button (Top-Right) ---
    tft.fillRoundRect(255, 4, 60, 28, 6, btnCol);
    tft.setTextColor(TFT_WHITE, btnCol);
    tft.setTextDatum(MC_DATUM);
    tft.drawString("HOME", 285, 18, 2);

    tft.drawLine(0, 36, 320, 36, tft.color565(55, 55, 55));

    // --- Station Info Card ---
    tft.fillRoundRect(20, 54, 280, 42, 8, cardBg);
    tft.setTextColor(TFT_CYAN, cardBg);
    tft.setTextDatum(MC_DATUM);
    tft.drawString("BBC Radio 4 FM", 160, 75, 4);

    // --- Play Button (x = 60..260, y = 112..168) ---
    tft.fillRoundRect(60, 112, 200, 56, 10, playCol);
    tft.setTextColor(TFT_WHITE, playCol);
    tft.drawString("PLAY RADIO", 160, 140, 4);

    // --- Hint Footer ---
    tft.setTextColor(mutCol, bgCol);
    tft.drawString("Screen sleeps during playback", 160, 194, 2);
    tft.drawString("Tap anywhere to wake & stop", 160, 214, 2);
}

void init_radio_app()
{
    draw_radio_screen();
    radio_initialized = true;
}

void run_radio_app()
{
    if (!radio_initialized)
    {
        init_radio_app();
    }

    int16_t tx, ty;
    if (get_mapped_touch(tx, ty))
    {
        // 1. HOME Button (Top-Right)
        if (tx >= 250 && ty <= 38)
        {
            radio_initialized = false;
            currentApp = APP_HOME;
            delay(200);
            return;
        }

        // 2. PLAY RADIO Button
        if (tx >= 60 && tx <= 260 && ty >= 112 && ty <= 168)
        {
            if (!isPlayingRadio)
            {
                Serial.println("Radio button clicked. Queuing start...");
                pendingRadioStart = true;
                delay(200);
            }
        }
    }
}