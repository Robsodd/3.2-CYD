#ifndef SUMMARY_MONITOR_APP_H
#define SUMMARY_MONITOR_APP_H

#include <TFT_eSPI.h>
#include "Config.h"

extern TFT_eSPI tft;
extern AppState currentApp;
extern std::vector<IrisInstance> monitorInstances;
extern bool get_mapped_touch(int16_t &outX, int16_t &outY);
/*
// --- State Variables ---
static bool is_summary_loaded = false;
static uint32_t last_summary_refresh = 0;
static int prevOk = -1, prevQueue = -1, prevInact = -1, prevErr = -1, prevOther = -1, prevInst = -1;

static void drawKpiCard(int x, int y, int w, int h, const char *label, int value, uint16_t accentCol, bool active)
{
    uint16_t cardBg    = tft.color565(30, 32, 36);
    uint16_t mutedCol  = tft.color565(90, 95, 105);
    uint16_t borderCol = active ? accentCol : tft.color565(48, 52, 58);

    // Card base & border
    tft.fillRoundRect(x, y, w, h, 8, cardBg);
    tft.drawRoundRect(x, y, w, h, 8, borderCol);

    // Left accent bar
    tft.fillRoundRect(x + 1, y + 1, 5, h - 2, 2, active ? accentCol : tft.color565(55, 58, 65));

    // Circular status badge (matches Epic Radar TIE viewer)
    tft.fillCircle(x + 18, y + (h / 2), 5, active ? accentCol : mutedCol);

    // Label on left
    tft.setTextColor(active ? TFT_WHITE : mutedCol, cardBg);
    tft.setTextDatum(ML_DATUM);
    tft.drawString(label, x + 29, y + (h / 2), 2);

    // Metric value on right
    tft.setTextColor(active ? accentCol : mutedCol, cardBg);
    tft.setTextDatum(MR_DATUM);
    tft.drawString(String(value), x + w - 10, y + (h / 2) + 1, 4);
}

static void draw_summary_screen(int totalOk, int totalQueue, int totalInact, int totalErr, int totalOther, int instCount)
{
    uint16_t bgCol      = tft.color565(18, 18, 18);
    uint16_t btnCol     = tft.color565(45, 45, 45);
    uint16_t divCol     = tft.color565(55, 55, 55);

    // Epic Radar TIE Viewer Palette
    uint16_t greenCol   = tft.color565(0, 200, 81);    // #00C851 - OK / CONNECTED / ACTIVE
    uint16_t redCol     = tft.color565(255, 68, 68);   // #ff4444 - ERROR / DISCONNECTED
    uint16_t purpleCol  = tft.color565(153, 0, 204);   // #9900cc - QUEUEING / RETRY
    uint16_t yellowCol  = tft.color565(255, 255, 0);   // #ffff00 - INACTIVE
    uint16_t grayCol    = tft.color565(158, 158, 158); // #9e9e9e - OTHER / UNKNOWN

    tft.fillScreen(bgCol);

    // --- Header Bar ---
    tft.setTextColor(TFT_WHITE, bgCol);
    tft.setTextDatum(ML_DATUM);
    tft.drawString("GLOBAL SUMMARY", 10, 18, 2);

    // --- Home Button (Top-Right) ---
    tft.fillRoundRect(255, 4, 60, 28, 6, btnCol);
    tft.setTextColor(TFT_WHITE, btnCol);
    tft.setTextDatum(MC_DATUM);
    tft.drawString("HOME", 285, 18, 2);

    tft.drawLine(0, 36, 320, 36, divCol);

    // --- Overall Status Banner ---
    int totalComps = totalOk + totalQueue + totalInact + totalErr + totalOther;
    uint16_t bannerAccent = grayCol;
    const char *bannerText = "WAITING FOR DATA";

    if (totalErr > 0) {
        bannerAccent = redCol;
        bannerText = "ERRORS / DISCONNECTED";
    } else if (totalQueue > 0) {
        bannerAccent = purpleCol;
        bannerText = "QUEUEING / RETRY";
    } else if (totalInact > 0) {
        bannerAccent = yellowCol;
        bannerText = "INACTIVE COMPONENTS";
    } else if (totalOk > 0) {
        bannerAccent = greenCol;
        bannerText = "ALL SYSTEMS NOMINAL";
    } else if (totalOther > 0) {
        bannerAccent = grayCol;
        bannerText = "UNKNOWN STATUS";
    }

    uint16_t bannerBg = tft.color565(28, 30, 34);
    tft.fillRoundRect(10, 44, 300, 30, 6, bannerBg);
    tft.fillCircle(24, 59, 5, bannerAccent);

    tft.setTextColor(bannerAccent, bannerBg);
    tft.setTextDatum(ML_DATUM);
    tft.drawString(bannerText, 38, 59, 2);

    tft.setTextColor(grayCol, bannerBg);
    tft.setTextDatum(MR_DATUM);
    tft.drawString(String(instCount) + " INST", 300, 59, 2);

    // --- 2x2 KPI Cards ---
    int cardW = 146;
    int cardH = 50;

    drawKpiCard(10,  82,  cardW, cardH, "ERROR",    totalErr,   redCol,    totalErr > 0);
    drawKpiCard(164, 82,  cardW, cardH, "QUEUE",    totalQueue, purpleCol, totalQueue > 0);
    drawKpiCard(10,  138, cardW, cardH, "INACTIVE", totalInact, yellowCol, totalInact > 0);
    drawKpiCard(164, 138, cardW, cardH, "OK",       totalOk,    greenCol,  totalOk > 0);

    // --- Proportional Health Bar (5 States) ---
    int barX = 10, barY = 196, barW = 300, barH = 12;
    tft.fillRoundRect(barX, barY, barW, barH, 4, tft.color565(35, 38, 42));

    if (totalComps > 0) {
        int okW    = (totalOk * barW) / totalComps;
        int inactW = (totalInact * barW) / totalComps;
        int queueW = (totalQueue * barW) / totalComps;
        int errW   = (totalErr * barW) / totalComps;
        int otherW = barW - okW - inactW - queueW - errW;

        int curX = barX;
        if (okW > 0)    { tft.fillRect(curX, barY, okW,    barH, greenCol);  curX += okW; }
        if (inactW > 0) { tft.fillRect(curX, barY, inactW, barH, yellowCol); curX += inactW; }
        if (queueW > 0) { tft.fillRect(curX, barY, queueW, barH, purpleCol); curX += queueW; }
        if (errW > 0)   { tft.fillRect(curX, barY, errW,   barH, redCol);    curX += errW; }
        if (otherW > 0) { tft.fillRect(curX, barY, otherW, barH, grayCol); }
    }

    // --- Footer ---
    tft.setTextColor(grayCol, bgCol);
    tft.setTextDatum(ML_DATUM);
    tft.drawString("Total: " + String(totalComps), 10, 224, 2);

    if (totalOther > 0) {
        tft.setTextDatum(MC_DATUM);
        tft.drawString("Other: " + String(totalOther), 160, 224, 2);
    }

    int healthPct = (totalComps > 0) ? (totalOk * 100) / totalComps : 0;
    tft.setTextDatum(MR_DATUM);
    tft.drawString(String(healthPct) + "% OK", 310, 224, 2);
}

void run_summary_app()
{
    bool shouldCheck = !is_summary_loaded || (millis() - last_summary_refresh > 2000);

    if (shouldCheck)
    {
        int totalOk = 0, totalQueue = 0, totalInact = 0, totalErr = 0, totalOther = 0;
        for (auto &inst : monitorInstances)
        {
            for (auto &comp : inst.components)
            {
                if (comp.status == 1)      totalOk++;
                else if (comp.status == 0) totalErr++;
                else if (comp.status == 2) totalQueue++;
                else if (comp.status == 3) totalInact++;
                else                       totalOther++;
            }
        }
        int instCount = (int)monitorInstances.size();

        if (!is_summary_loaded ||
            totalOk != prevOk ||
            totalQueue != prevQueue ||
            totalInact != prevInact ||
            totalErr != prevErr ||
            totalOther != prevOther ||
            instCount != prevInst)
        {
            draw_summary_screen(totalOk, totalQueue, totalInact, totalErr, totalOther, instCount);
            prevOk = totalOk;
            prevQueue = totalQueue;
            prevInact = totalInact;
            prevErr = totalErr;
            prevOther = totalOther;
            prevInst = instCount;
        }

        is_summary_loaded = true;
        last_summary_refresh = millis();
    }

    // Check HOME button tap (top-right)
    int16_t tx, ty;
    if (get_mapped_touch(tx, ty))
    {
        if (tx >= 250 && ty <= 38)
        {
            is_summary_loaded = false;
            prevOk = prevQueue = prevInact = prevErr = prevOther = prevInst = -1;
            currentApp = APP_HOME;
            delay(200);
        }
    }
}
*/

void run_summary_app()
{
    currentApp = APP_HOME;
}
void init_summary_app()
{
    // BLE handles real-time updates natively
}

#endif