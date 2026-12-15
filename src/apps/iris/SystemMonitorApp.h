#ifndef SYSTEM_MONITOR_APP_H
#define SYSTEM_MONITOR_APP_H

#include <algorithm>
#include <vector>
#include <TFT_eSPI.h>
#include <Preferences.h>
#include "Config.h"
#include "HeaderBar.h"

extern TFT_eSPI tft;
extern Preferences preferences;
extern AppState currentApp;
extern String currentBrowserTime;
extern uint32_t lastBleDataTime;
extern bool get_mapped_touch(int16_t &outX, int16_t &outY);

// --- Monitor Globals (shared with main.cpp & HeaderBar.h) ---
std::vector<IrisInstance> monitorInstances;
uint32_t themeColors[5] = {0x00FF00, 0x00FFFF, 0xFFFF00, 0xFF00FF, 0xFFFFFF};
int themeColorIndex = 0;
bool isInterruptActive = false;

// Sentinel value for permanent ignore (until status changes or manually unignored)
static const uint32_t IGNORE_PERMANENT = 0xFFFFFFFFUL;



// --- Persistent Permanent Ignore Storage (NVS) ---
struct PermIgnoreEntry {
    String instName;
    String compNs;
    String compName;
    int status;
};

static std::vector<PermIgnoreEntry> savedPermIgnores;
static bool permIgnoresLoaded = false;

static void savePermIgnores()
{
    String serialized = "";
    for (const auto &entry : savedPermIgnores) {
        serialized += entry.instName + "|" + entry.compNs + "|" + entry.compName + "|" + String(entry.status) + "\n";
    }
    preferences.begin("rainbow", false);
    preferences.putString("perm_ign", serialized);
    preferences.end();
}

void loadPermIgnores()
{
    if (permIgnoresLoaded) return;
    savedPermIgnores.clear();

    preferences.begin("rainbow", true);
    String raw = preferences.getString("perm_ign", "");
    preferences.end();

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
        int p3 = (p2 != -1) ? line.indexOf('|', p2 + 1) : -1;
        if (p1 == -1 || p2 == -1 || p3 == -1) continue;

        PermIgnoreEntry entry;
        entry.instName = line.substring(0, p1);
        entry.compNs   = line.substring(p1 + 1, p2);
        entry.compName = line.substring(p2 + 1, p3);
        entry.status   = line.substring(p3 + 1).toInt();
        savedPermIgnores.push_back(entry);
    }

    permIgnoresLoaded = true;
}

void setPermIgnore(const String &instName, const String &compNs, const String &compName, int status)
{
    loadPermIgnores();
    String ns = (compNs.length() > 0) ? compNs : "Default";

    for (auto &entry : savedPermIgnores) {
        if (entry.instName == instName && entry.compNs == ns && entry.compName == compName) {
            entry.status = status;
            savePermIgnores();
            return;
        }
    }

    savedPermIgnores.push_back({instName, ns, compName, status});
    savePermIgnores();
}

void removePermIgnore(const String &instName, const String &compNs, const String &compName)
{
    loadPermIgnores();
    String ns = (compNs.length() > 0) ? compNs : "Default";

    for (auto it = savedPermIgnores.begin(); it != savedPermIgnores.end(); ++it) {
        if (it->instName == instName && it->compNs == ns && it->compName == compName) {
            savedPermIgnores.erase(it);
            savePermIgnores();
            return;
        }
    }
}

void applyPermIgnoreIfSaved(const String &instName, IrisComponent &comp)
{
    loadPermIgnores();
    String ns = (comp.ns.length() > 0) ? comp.ns : "Default";

    for (auto it = savedPermIgnores.begin(); it != savedPermIgnores.end(); ++it) {
        if (it->instName == instName && it->compNs == ns && it->compName == comp.name) {
            if (it->status == comp.status) {
                comp.ignoreUntil = IGNORE_PERMANENT;
                comp.ignoredStatus = comp.status;
            } else {
                // Status changed while offline -> auto-clear saved ignore
                savedPermIgnores.erase(it);
                savePermIgnores();
            }
            return;
        }
    }
}

void draw_monitor_icon(int cx, int cy, uint16_t col, uint16_t bg) {
    // Heartbeat / pulse line
    tft.drawLine(cx - 8, cy,     cx - 4, cy,     col);
    tft.drawLine(cx - 4, cy,     cx - 2, cy - 6, col);
    tft.drawLine(cx - 2, cy - 6, cx + 2, cy + 6, col);
    tft.drawLine(cx + 2, cy + 6, cx + 4, cy,     col);
    tft.drawLine(cx + 4, cy,     cx + 8, cy,     col);
}

// --- View State ---
enum MonitorView {
    VIEW_SUMMARY = 0,
    VIEW_FILTERED_LIST = 1,
    VIEW_IGNORE_MODAL = 2
};

struct DisplayRow {
    bool isHeader;
    String text;
    String rightText;
    uint16_t accentCol;
    String instName;
    String compName;
    String compNs;
};

static MonitorView activeView = VIEW_SUMMARY;
static int activeStatusFilter = 0; // 0=ERR, 2=QUEUE, 3=INACT, 1=OK, 4=OTHER, 5=IGNORED
static int listScrollOffset = 0;
bool is_sysmon_loaded = false;
static uint32_t last_sysmon_refresh = 0;
static int prevOk = -1, prevQueue = -1, prevInact = -1, prevErr = -1, prevOther = -1, prevIgnored = -1, prevInst = -1;

// Selected component for Ignore Modal (stored by keys to stay safe across BLE vector resizes)
static String modalInstName = "";
static String modalCompName = "";
static String modalCompNs   = "";

// Status cycle order for < PREV / NEXT > on the drill-down screen
static const int statusOrder[6] = {0, 2, 3, 1, 4, 5};

// --- Ignore Helpers ---
static bool isCompIgnored(const IrisComponent &comp)
{
    if (comp.ignoreUntil == 0) return false;
    if (comp.status != comp.ignoredStatus) return false;
    if (comp.ignoreUntil == IGNORE_PERMANENT) return true;
    if ((int32_t)(millis() - comp.ignoreUntil) >= 0) return false;
    return true;
}

static void cleanupExpiredIgnores()
{
    uint32_t now = millis();
    for (auto &inst : monitorInstances) {
        for (auto &comp : inst.components) {
            if (comp.ignoreUntil != 0) {
                bool statusChanged = (comp.status != comp.ignoredStatus);
                bool timerExpired  = (comp.ignoreUntil != IGNORE_PERMANENT) && ((int32_t)(now - comp.ignoreUntil) >= 0);
                if (statusChanged || timerExpired) {
                    if (statusChanged && comp.ignoreUntil == IGNORE_PERMANENT) {
                        removePermIgnore(inst.name, comp.ns, comp.name);
                    }
                    comp.ignoreUntil = 0;
                    comp.ignoredStatus = -1;
                }
            }
        }
    }
}

static String formatRemainingTime(uint32_t ignoreUntil)
{
    if (ignoreUntil == 0) return "";
    if (ignoreUntil == IGNORE_PERMANENT) return "PERM";
    int32_t remMs = (int32_t)(ignoreUntil - millis());
    if (remMs <= 0) return "0m";
    uint32_t remMin = (remMs + 59999) / 60000;
    if (remMin >= 60) {
        return String(remMin / 60) + "h";
    }
    return String(remMin) + "m";
}

static IrisComponent *findComponent(const String &instName, const String &compName, const String &compNs)
{
    for (auto &inst : monitorInstances) {
        if (inst.name != instName) continue;
        for (auto &comp : inst.components) {
            String ns = (comp.ns.length() > 0) ? comp.ns : "Default";
            if (comp.name == compName && ns == compNs) {
                return &comp;
            }
        }
    }
    return nullptr;
}

static uint16_t getStatusColor(int status)
{
    if (status == 1) return tft.color565(0, 200, 81);    // #00C851 - OK
    if (status == 0) return tft.color565(255, 68, 68);   // #ff4444 - ERROR
    if (status == 2) return tft.color565(153, 0, 204);   // #9900cc - QUEUE
    if (status == 3) return tft.color565(158, 158, 158); // #9e9e9e - INACTIVE / DISABLED
    if (status == 5) return tft.color565(0, 180, 216);   // #00B4D8 - IGNORED
    return tft.color565(255, 255, 0);                    // #ffff00 - OTHER / UNKNOWN
}

static const char *getStatusLabel(int status)
{
    if (status == 1) return "OK";
    if (status == 0) return "ERRORS";
    if (status == 2) return "QUEUEING";
    if (status == 3) return "INACTIVE";
    if (status == 5) return "IGNORED";
    return "OTHER";
}

static bool matchesFilter(const IrisComponent &comp, int filterStatus)
{
    bool ignored = isCompIgnored(comp);
    if (filterStatus == 5) return ignored;
    if (ignored) return false; // Hide ignored alerts from active categories

    if (filterStatus == 4) {
        return (comp.status != 0 && comp.status != 1 && comp.status != 2 && comp.status != 3);
    }
    return comp.status == filterStatus;
}

static void drawKpiCard(int x, int y, int w, int h, const char *label, int value, uint16_t accentCol, bool active)
{
    uint16_t cardBg    = tft.color565(30, 32, 36);
    uint16_t mutedCol  = tft.color565(90, 95, 105);
    uint16_t borderCol = active ? accentCol : tft.color565(48, 52, 58);

    tft.fillRoundRect(x, y, w, h, 8, cardBg);
    tft.drawRoundRect(x, y, w, h, 8, borderCol);
    tft.fillRoundRect(x + 1, y + 1, 5, h - 2, 2, active ? accentCol : tft.color565(55, 58, 65));

    // Circular status badge
    tft.fillCircle(x + 18, y + (h / 2), (h >= 36) ? 5 : 4, active ? accentCol : mutedCol);

    // Label
    tft.setTextColor(active ? TFT_WHITE : mutedCol, cardBg);
    tft.setTextDatum(ML_DATUM);
    tft.drawString(label, x + 28, y + (h / 2), 2);

    // Metric value
    tft.setTextColor(active ? accentCol : mutedCol, cardBg);
    tft.setTextDatum(MR_DATUM);
    tft.drawString(String(value), x + w - 10, y + (h / 2) + 1, (h >= 36) ? 4 : 2);
}

static void draw_summary_view(int totalOk, int totalQueue, int totalInact, int totalErr, int totalOther, int totalIgnored, int instCount)
{
    uint16_t bgCol     = tft.color565(18, 18, 18);
    uint16_t greenCol  = getStatusColor(1);
    uint16_t redCol    = getStatusColor(0);
    uint16_t purpleCol = getStatusColor(2);
    uint16_t grayCol   = getStatusColor(3);
    uint16_t yellowCol = getStatusColor(4);
    uint16_t cyanCol   = getStatusColor(5);

    tft.fillScreen(bgCol);

    // --- Shared Header Bar (Compact Home Icon) ---
    drawGlobalHeader("SYSTEM SUMMARY", "HOME");

    // --- Overall Status Banner ---
    int totalComps = totalOk + totalQueue + totalInact + totalErr + totalOther + totalIgnored;
    uint16_t bannerAccent = grayCol;
    const char *bannerText = "WAITING FOR DATA";

    if (totalErr > 0)          { bannerAccent = redCol;    bannerText = "ERRORS / DISCONNECTED"; }
    else if (totalQueue > 0)   { bannerAccent = purpleCol; bannerText = "QUEUEING / RETRY"; }
    else if (totalOther > 0)   { bannerAccent = yellowCol; bannerText = "OTHER / UNKNOWN"; }
    else if (totalOk > 0)      { bannerAccent = greenCol;  bannerText = "ALL SYSTEMS NOMINAL"; }
    else if (totalInact > 0)   { bannerAccent = grayCol;   bannerText = "INACTIVE ONLY"; }
    else if (totalIgnored > 0) { bannerAccent = cyanCol;   bannerText = "ALERTS SNOOZED"; }

    uint16_t bannerBg = tft.color565(28, 30, 34);
    tft.fillRoundRect(10, 42, 300, 26, 6, bannerBg);
    tft.fillCircle(24, 55, 5, bannerAccent);

    tft.setTextColor(bannerAccent, bannerBg);
    tft.setTextDatum(ML_DATUM);
    tft.drawString(bannerText, 38, 55, 2);

    tft.setTextColor(grayCol, bannerBg);
    tft.setTextDatum(MR_DATUM);
    tft.drawString(String(instCount) + " INST", 300, 55, 2);

    // --- 2x2 Primary KPI Cards ---
    drawKpiCard(10,  74,  146, 42, "ERROR",    totalErr,   redCol,    totalErr > 0);
    drawKpiCard(164, 74,  146, 42, "QUEUE",    totalQueue, purpleCol, totalQueue > 0);
    drawKpiCard(10,  122, 146, 42, "INACTIVE", totalInact, grayCol,   totalInact > 0);
    drawKpiCard(164, 122, 146, 42, "OK",       totalOk,    greenCol,  totalOk > 0);

    // --- Bottom Row: OTHER & IGNORED Side-by-Side ---
    drawKpiCard(10,  170, 146, 28, "OTHER",   totalOther,   yellowCol, totalOther > 0);
    drawKpiCard(164, 170, 146, 28, "IGNORED", totalIgnored, cyanCol,   totalIgnored > 0);

    // --- Proportional Health Bar ---
    int barX = 10, barY = 204, barW = 300, barH = 10;
    tft.fillRoundRect(barX, barY, barW, barH, 4, tft.color565(35, 38, 42));

    if (totalComps > 0) {
        int okW    = (totalOk * barW) / totalComps;
        int inactW = (totalInact * barW) / totalComps;
        int ignW   = (totalIgnored * barW) / totalComps;
        int otherW = (totalOther * barW) / totalComps;
        int queueW = (totalQueue * barW) / totalComps;
        int errW   = barW - okW - inactW - ignW - otherW - queueW;

        int curX = barX;
        if (okW > 0)    { tft.fillRect(curX, barY, okW,    barH, greenCol);  curX += okW; }
        if (inactW > 0) { tft.fillRect(curX, barY, inactW, barH, grayCol);   curX += inactW; }
        if (ignW > 0)   { tft.fillRect(curX, barY, ignW,   barH, cyanCol);   curX += ignW; }
        if (otherW > 0) { tft.fillRect(curX, barY, otherW, barH, yellowCol); curX += otherW; }
        if (queueW > 0) { tft.fillRect(curX, barY, queueW, barH, purpleCol); curX += queueW; }
        if (errW > 0)   { tft.fillRect(curX, barY, errW,   barH, redCol); }
    }

    // --- Footer ---
    tft.setTextColor(grayCol, bgCol);
    tft.setTextDatum(ML_DATUM);
    tft.drawString("Total: " + String(totalComps), 10, 228, 2);

    int healthPct = (totalComps > 0) ? (totalOk * 100) / totalComps : 0;
    tft.setTextDatum(MR_DATUM);
    tft.drawString(String(healthPct) + "% OK", 310, 228, 2);
}

// Build grouped rows: Server -> Namespace -> Component
static std::vector<DisplayRow> buildFilteredRows(int filterStatus, int &outMatchCount)
{
    std::vector<DisplayRow> rows;
    outMatchCount = 0;

    for (const auto &inst : monitorInstances) {
        std::vector<const IrisComponent *> matches;
        for (const auto &comp : inst.components) {
            if (matchesFilter(comp, filterStatus)) {
                matches.push_back(&comp);
            }
        }
        if (matches.empty()) continue;

        outMatchCount += (int)matches.size();

        std::sort(matches.begin(), matches.end(), [](const IrisComponent *a, const IrisComponent *b) {
            if (a->ns != b->ns) return a->ns < b->ns;
            return a->name < b->name;
        });

        String currentNs = "";
        for (const auto *comp : matches) {
            String nsLabel = (comp->ns.length() > 0) ? comp->ns : "Default";
            if (nsLabel != currentNs) {
                currentNs = nsLabel;
                rows.push_back({true, inst.name + " / " + currentNs, "", inst.color, inst.name, "", currentNs});
            }
            String rem = (filterStatus == 5) ? formatRemainingTime(comp->ignoreUntil) : "";
            uint16_t dotCol = (filterStatus == 5) ? getStatusColor(comp->status) : getStatusColor(filterStatus);
            rows.push_back({false, comp->name, rem, dotCol, inst.name, comp->name, currentNs});
        }
    }

    return rows;
}

static void draw_filtered_list_view()
{
    uint16_t bgCol     = tft.color565(18, 18, 18);
    uint16_t cardBg    = tft.color565(30, 32, 36);
    uint16_t headerBg  = tft.color565(24, 28, 36);
    uint16_t btnCol    = tft.color565(45, 48, 54);
    uint16_t mutCol    = tft.color565(140, 145, 155);
    uint16_t accentCol = getStatusColor(activeStatusFilter);

    int matchCount = 0;
    std::vector<DisplayRow> rows = buildFilteredRows(activeStatusFilter, matchCount);

    tft.fillScreen(bgCol);

    // --- Header ---
    tft.fillCircle(16, 18, 5, accentCol);
    tft.setTextColor(accentCol, bgCol);
    tft.setTextDatum(ML_DATUM);
    tft.drawString(String(getStatusLabel(activeStatusFilter)) + " (" + String(matchCount) + ")", 28, 18, 2);

    // --- BACK Button (Top-Right -> Summary) ---
    tft.fillRoundRect(255, 4, 60, 28, 6, btnCol);
    tft.setTextColor(TFT_WHITE, btnCol);
    tft.setTextDatum(MC_DATUM);
    tft.drawString("BACK", 285, 18, 2);

    tft.drawLine(0, 36, 320, 36, tft.color565(55, 55, 55));

    // --- Grouped Rows (6 per page) ---
    const int rowsPerPage = 6;
    int totalRows = (int)rows.size();
    int totalPages = max(1, (totalRows + rowsPerPage - 1) / rowsPerPage);

    if (listScrollOffset >= totalRows) listScrollOffset = 0;
    int currentPage = (listScrollOffset / rowsPerPage) + 1;

    if (totalRows == 0) {
        tft.setTextColor(mutCol, bgCol);
        tft.setTextDatum(MC_DATUM);
        tft.drawString("No components in this state", 160, 120, 2);
    } else {
        int yPos = 42;
        for (int i = 0; i < rowsPerPage; i++) {
            int idx = listScrollOffset + i;
            if (idx >= totalRows) break;

            const DisplayRow &row = rows[idx];
            if (row.isHeader) {
                tft.fillRoundRect(10, yPos, 300, 22, 4, headerBg);
                tft.fillRect(10, yPos + 2, 4, 18, row.accentCol);

                String hdr = row.text;
                if (hdr.length() > 34) hdr = hdr.substring(0, 33) + ".";
                tft.setTextColor(row.accentCol, headerBg);
                tft.setTextDatum(ML_DATUM);
                tft.drawString(hdr, 20, yPos + 11, 2);
            } else {
                tft.fillRoundRect(16, yPos, 294, 22, 4, cardBg);
                tft.fillCircle(26, yPos + 11, 3, row.accentCol);

                int maxLen = (row.rightText.length() > 0) ? 25 : 32;
                String cname = row.text;
                if ((int)cname.length() > maxLen) cname = cname.substring(0, maxLen - 1) + ".";
                tft.setTextColor(TFT_WHITE, cardBg);
                tft.setTextDatum(ML_DATUM);
                tft.drawString(cname, 35, yPos + 11, 2);

                if (row.rightText.length() > 0) {
                    tft.setTextColor(getStatusColor(5), cardBg);
                    tft.setTextDatum(MR_DATUM);
                    tft.drawString(row.rightText, 304, yPos + 11, 2);
                }
            }
            yPos += 26;
        }
    }

    // --- Footer Navigation ---
    uint16_t barBg = tft.color565(24, 26, 30);
    tft.fillRect(0, 204, 320, 36, barBg);
    tft.drawLine(0, 204, 320, 204, tft.color565(50, 54, 60));

    // < PREV status
    tft.fillRoundRect(8, 209, 68, 26, 5, btnCol);
    tft.setTextColor(TFT_WHITE, btnCol);
    tft.setTextDatum(MC_DATUM);
    tft.drawString("< PREV", 42, 222, 2);

    // NEXT > status
    tft.fillRoundRect(244, 209, 68, 26, 5, btnCol);
    tft.drawString("NEXT >", 278, 222, 2);

    if (totalPages > 1) {
        tft.fillRoundRect(86, 209, 44, 26, 5, btnCol);
        tft.drawString("UP", 108, 222, 2);

        tft.setTextColor(mutCol, barBg);
        tft.drawString(String(currentPage) + "/" + String(totalPages), 160, 222, 2);

        tft.fillRoundRect(190, 209, 44, 26, 5, btnCol);
        tft.drawString("DN", 212, 222, 2);
    } else {
        tft.setTextColor(mutCol, barBg);
        tft.drawString("1/1", 160, 222, 2);
    }
}

static void draw_ignore_modal()
{
    uint16_t bgCol     = tft.color565(18, 18, 18);
    uint16_t cardBg    = tft.color565(30, 34, 42);
    uint16_t btnCol    = tft.color565(45, 50, 60);
    uint16_t cyanCol   = getStatusColor(5);
    uint16_t greenCol  = getStatusColor(1);
    uint16_t amberCol  = tft.color565(255, 185, 40);
    uint16_t mutCol    = tft.color565(150, 155, 165);

    IrisComponent *comp = findComponent(modalInstName, modalCompName, modalCompNs);
    bool alreadyIgnored = (comp != nullptr) && isCompIgnored(*comp);

    tft.fillScreen(bgCol);

    // --- Header ---
    tft.setTextColor(cyanCol, bgCol);
    tft.setTextDatum(ML_DATUM);
    tft.drawString("SNOOZE ALERT", 10, 18, 2);

    tft.fillRoundRect(255, 4, 60, 28, 6, btnCol);
    tft.setTextColor(TFT_WHITE, btnCol);
    tft.setTextDatum(MC_DATUM);
    tft.drawString("BACK", 285, 18, 2);

    tft.drawLine(0, 36, 320, 36, tft.color565(55, 55, 55));

    // --- Component Info Box ---
    tft.fillRoundRect(10, 42, 300, 38, 6, cardBg);
    String title = modalCompName;
    if (title.length() > 30) title = title.substring(0, 29) + ".";
    tft.setTextColor(TFT_WHITE, cardBg);
    tft.setTextDatum(ML_DATUM);
    tft.drawString(title, 18, 54, 2);

    String sub = modalInstName + " / " + modalCompNs;
    if (sub.length() > 34) sub = sub.substring(0, 33) + ".";
    tft.setTextColor(mutCol, cardBg);
    tft.drawString(sub, 18, 70, 1);

    // --- 2x2 Timed Duration Buttons ---
    const char *labels[4] = {"15 MIN", "1 HOUR", "4 HOURS", "24 HOURS"};
    int bx[2] = {10, 164};
    int by[2] = {86, 126};

    for (int i = 0; i < 4; i++) {
        int col = i % 2;
        int row = i / 2;
        tft.fillRoundRect(bx[col], by[row], 146, 34, 8, btnCol);
        tft.drawRoundRect(bx[col], by[row], 146, 34, 8, cyanCol);
        tft.setTextColor(TFT_WHITE, btnCol);
        tft.setTextDatum(MC_DATUM);
        tft.drawString(labels[i], bx[col] + 73, by[row] + 17, 2);
    }

    // --- Full-Width Permanent Ignore Button (Saved to NVS) ---
    tft.fillRoundRect(10, 166, 300, 30, 8, btnCol);
    tft.drawRoundRect(10, 166, 300, 30, 8, amberCol);
    tft.setTextColor(amberCol, btnCol);
    tft.setTextDatum(MC_DATUM);
    tft.drawString("PERMANENT (UNTIL STATUS CHANGES)", 160, 181, 2);

    // --- Bottom Action Row ---
    if (alreadyIgnored) {
        tft.fillRoundRect(10, 202, 146, 32, 8, greenCol);
        tft.setTextColor(TFT_BLACK, greenCol);
        tft.setTextDatum(MC_DATUM);
        tft.drawString("UNIGNORE", 83, 218, 2);

        tft.fillRoundRect(164, 202, 146, 32, 8, btnCol);
        tft.setTextColor(TFT_WHITE, btnCol);
        tft.drawString("CANCEL", 237, 218, 2);
    } else {
        tft.fillRoundRect(10, 202, 300, 32, 8, btnCol);
        tft.setTextColor(TFT_WHITE, btnCol);
        tft.setTextDatum(MC_DATUM);
        tft.drawString("CANCEL", 160, 218, 2);
    }
}

void run_monitor_app()
{
    if (!is_sysmon_loaded) {
        activeView = VIEW_SUMMARY;
        listScrollOffset = 0;
        prevOk = prevQueue = prevInact = prevErr = prevOther = prevIgnored = prevInst = -1;
    }

    // Periodic refresh on Summary view
    if (activeView == VIEW_SUMMARY && (!is_sysmon_loaded || millis() - last_sysmon_refresh > 2000)) {
        cleanupExpiredIgnores();

        int totalOk = 0, totalQueue = 0, totalInact = 0, totalErr = 0, totalOther = 0, totalIgnored = 0;
        for (auto &inst : monitorInstances) {
            for (auto &comp : inst.components) {
                if (isCompIgnored(comp))   totalIgnored++;
                else if (comp.status == 1) totalOk++;
                else if (comp.status == 0) totalErr++;
                else if (comp.status == 2) totalQueue++;
                else if (comp.status == 3) totalInact++;
                else                       totalOther++;
            }
        }
        int instCount = (int)monitorInstances.size();

        if (!is_sysmon_loaded ||
            totalOk != prevOk || totalQueue != prevQueue || totalInact != prevInact ||
            totalErr != prevErr || totalOther != prevOther || totalIgnored != prevIgnored || instCount != prevInst) {
            draw_summary_view(totalOk, totalQueue, totalInact, totalErr, totalOther, totalIgnored, instCount);
            prevOk = totalOk;
            prevQueue = totalQueue;
            prevInact = totalInact;
            prevErr = totalErr;
            prevOther = totalOther;
            prevIgnored = totalIgnored;
            prevInst = instCount;
        }
        is_sysmon_loaded = true;
        last_sysmon_refresh = millis();
    }

    // Keep shared header live on Summary view
    if (activeView == VIEW_SUMMARY) {
        updateGlobalHeader();
    }

    int16_t tx, ty;
    if (!get_mapped_touch(tx, ty)) return;

    // ==========================================
    // TOUCH: VIEW_SUMMARY
    // ==========================================
    if (activeView == VIEW_SUMMARY) {
        HeaderTouchResult hdrRes = handleGlobalHeaderTouch(tx, ty);
        if (hdrRes == HDR_TOUCH_RIGHT_BTN) {
            is_sysmon_loaded = false;
            currentApp = APP_HOME;
            delay(200);
            return;
        }
        if (hdrRes == HDR_TOUCH_HANDLED) {
            return;
        }

        int chosenStatus = -1;
        if (ty >= 74 && ty <= 116) {
            if (tx >= 10 && tx <= 156)       chosenStatus = 0; // ERROR
            else if (tx >= 164 && tx <= 310) chosenStatus = 2; // QUEUE
        } else if (ty >= 122 && ty <= 164) {
            if (tx >= 10 && tx <= 156)       chosenStatus = 3; // INACTIVE
            else if (tx >= 164 && tx <= 310) chosenStatus = 1; // OK
        } else if (ty >= 170 && ty <= 198) {
            if (tx >= 10 && tx <= 156)       chosenStatus = 4; // OTHER
            else if (tx >= 164 && tx <= 310) chosenStatus = 5; // IGNORED
        }

        if (chosenStatus != -1) {
            cleanupExpiredIgnores();
            activeStatusFilter = chosenStatus;
            listScrollOffset = 0;
            activeView = VIEW_FILTERED_LIST;
            draw_filtered_list_view();
            delay(200);
        }
        return;
    }

    // ==========================================
    // TOUCH: VIEW_FILTERED_LIST
    // ==========================================
    if (activeView == VIEW_FILTERED_LIST) {
        // BACK button (top-right -> Summary)
        if (tx >= 250 && ty <= 38) {
            activeView = VIEW_SUMMARY;
            is_sysmon_loaded = false;
            delay(200);
            return;
        }

        // Tap on a component row (Errors, Queues, Others, or Ignored) -> Snooze / Unignore Modal
        if (ty >= 42 && ty < 198 && (activeStatusFilter == 0 || activeStatusFilter == 2 || activeStatusFilter == 4 || activeStatusFilter == 5)) {
            int tappedRowIdx = (ty - 42) / 26;
            int dummyCount = 0;
            std::vector<DisplayRow> rows = buildFilteredRows(activeStatusFilter, dummyCount);
            int absIdx = listScrollOffset + tappedRowIdx;

            if (absIdx >= 0 && absIdx < (int)rows.size() && !rows[absIdx].isHeader) {
                modalInstName = rows[absIdx].instName;
                modalCompName = rows[absIdx].compName;
                modalCompNs   = rows[absIdx].compNs;
                activeView = VIEW_IGNORE_MODAL;
                draw_ignore_modal();
                delay(200);
                return;
            }
        }

        // Bottom Navigation Bar
        if (ty >= 200) {
            int curOrderIdx = 0;
            for (int i = 0; i < 6; i++) {
                if (statusOrder[i] == activeStatusFilter) { curOrderIdx = i; break; }
            }

            if (tx < 82) {
                curOrderIdx = (curOrderIdx + 5) % 6;
                activeStatusFilter = statusOrder[curOrderIdx];
                listScrollOffset = 0;
                draw_filtered_list_view();
            } else if (tx > 238) {
                curOrderIdx = (curOrderIdx + 1) % 6;
                activeStatusFilter = statusOrder[curOrderIdx];
                listScrollOffset = 0;
                draw_filtered_list_view();
            } else {
                int dummyCount = 0;
                int totalRows = (int)buildFilteredRows(activeStatusFilter, dummyCount).size();
                if (totalRows > 6) {
                    if (tx < 160 && listScrollOffset >= 6) {
                        listScrollOffset -= 6;
                        draw_filtered_list_view();
                    } else if (tx >= 160 && listScrollOffset + 6 < totalRows) {
                        listScrollOffset += 6;
                        draw_filtered_list_view();
                    }
                }
            }
            delay(200);
        }
        return;
    }

    // ==========================================
    // TOUCH: VIEW_IGNORE_MODAL
    // ==========================================
    if (activeView == VIEW_IGNORE_MODAL) {
        // BACK button (top-right)
        if (tx >= 250 && ty <= 38) {
            activeView = VIEW_FILTERED_LIST;
            draw_filtered_list_view();
            delay(200);
            return;
        }

        IrisComponent *comp = findComponent(modalInstName, modalCompName, modalCompNs);
        uint32_t chosenDurationMs = 0;
        bool setPermanent = false;

        if (ty >= 86 && ty <= 120) {
            if (tx >= 10 && tx <= 156)       chosenDurationMs = 15UL * 60UL * 1000UL;       // 15 MIN
            else if (tx >= 164 && tx <= 310) chosenDurationMs = 60UL * 60UL * 1000UL;       // 1 HOUR
        } else if (ty >= 126 && ty <= 160) {
            if (tx >= 10 && tx <= 156)       chosenDurationMs = 4UL * 60UL * 60UL * 1000UL; // 4 HOURS
            else if (tx >= 164 && tx <= 310) chosenDurationMs = 24UL * 60UL * 60UL * 1000UL;// 24 HOURS
        } else if (ty >= 166 && ty <= 196 && tx >= 10 && tx <= 310) {
            setPermanent = true;
        }

        if (setPermanent) {
            if (comp != nullptr) {
                comp->ignoreUntil = IGNORE_PERMANENT;
                comp->ignoredStatus = comp->status;
                setPermIgnore(modalInstName, modalCompNs, modalCompName, comp->status);
            }
            activeView = VIEW_FILTERED_LIST;
            draw_filtered_list_view();
            delay(200);
            return;
        }

        if (chosenDurationMs > 0) {
            if (comp != nullptr) {
                if (comp->ignoreUntil == IGNORE_PERMANENT) {
                    removePermIgnore(modalInstName, modalCompNs, modalCompName);
                }
                uint32_t expiry = millis() + chosenDurationMs;
                if (expiry == 0 || expiry == IGNORE_PERMANENT) expiry = 1;
                comp->ignoreUntil = expiry;
                comp->ignoredStatus = comp->status;
            }
            activeView = VIEW_FILTERED_LIST;
            draw_filtered_list_view();
            delay(200);
            return;
        }

        // Bottom Row: UNIGNORE / CANCEL
        if (ty >= 202 && ty <= 236) {
            bool alreadyIgnored = (comp != nullptr) && isCompIgnored(*comp);
            if (alreadyIgnored && tx >= 10 && tx <= 156) {
                if (comp->ignoreUntil == IGNORE_PERMANENT) {
                    removePermIgnore(modalInstName, modalCompNs, modalCompName);
                }
                comp->ignoreUntil = 0;
                comp->ignoredStatus = -1;
            }
            activeView = VIEW_FILTERED_LIST;
            draw_filtered_list_view();
            delay(200);
            return;
        }
    }
}

void init_monitor_app()
{
    loadPermIgnores();
}

#endif