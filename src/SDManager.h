#ifndef SD_MANAGER_H
#define SD_MANAGER_H

#include <Arduino.h>
#include <SPI.h>
#include <SD.h>
#include <vector>

#define SD_CS   5
#define SD_SCK  18
#define SD_MISO 19
#define SD_MOSI 23

static bool sdMounted = false;

static bool mountSDInternal() {
    pinMode(SD_CS, OUTPUT);
    digitalWrite(SD_CS, HIGH);
    pinMode(SD_MISO, INPUT_PULLUP);

    SPI.begin(SD_SCK, SD_MISO, SD_MOSI, SD_CS);
    if (!SD.begin(SD_CS, SPI, 4000000)) {
        sdMounted = false;
        return false;
    }

    uint8_t cardType = SD.cardType();
    if (cardType == CARD_NONE) {
        SD.end();
        sdMounted = false;
        return false;
    }

    sdMounted = true;
    return true;
}

void initSDManager() {
    if (!mountSDInternal()) {
        Serial.println("[SD] Mount FAILED");
        return;
    }

    uint64_t sizeMB = SD.cardSize() / (1024ULL * 1024ULL);
    Serial.printf("[SD] Mounted OK | Type=%u | Size=%llu MB\n", SD.cardType(), sizeMB);

    // Dump root directory on boot to confirm folder names & readable FAT table
    File root = SD.open("/");
    if (root && root.isDirectory()) {
        Serial.println("[SD] Root contents:");
        File f = root.openNextFile();
        while (f) {
            Serial.printf("     %s %s\n", f.isDirectory() ? "[DIR]" : "[FILE]", f.name());
            f.close();
            f = root.openNextFile();
        }
        root.close();
    } else {
        Serial.println("[SD] WARNING: Mounted, but failed to open '/'");
    }
}

bool remountSD() {
    Serial.println("[SD] Attempting remount...");
    SD.end();
    delay(50);
    bool ok = mountSDInternal();
    Serial.println(ok ? "[SD] Remount OK" : "[SD] Remount FAILED");
    return ok;
}

bool isSDReady() { return sdMounted; }

// Returns all matching files in a directory (filename-agnostic)
std::vector<String> getAllFiles(const char *dirPath, const char *extFilter = "")
{
    std::vector<String> results;
    if (!sdMounted) return results;

    File dir = SD.open(dirPath);
    if (!dir || !dir.isDirectory()) {
        // Retry once in case a power dip knocked the card out of SPI mode
        if (dir) dir.close();
        if (!remountSD()) return results;
        dir = SD.open(dirPath);
        if (!dir || !dir.isDirectory()) {
            if (dir) dir.close();
            return results;
        }
    }

    String filterLower = String(extFilter);
    filterLower.toLowerCase();

    File entry = dir.openNextFile();
    while (entry) {
        if (!entry.isDirectory()) {
            String name = String(entry.name());
            if (!name.startsWith(".") && name.indexOf("/.") == -1) {
                String lower = name;
                lower.toLowerCase();
                if (filterLower.length() == 0 || lower.endsWith(filterLower)) {
                    String fullPath = name.startsWith("/") ? name : String(dirPath) + "/" + name;
                    results.push_back(fullPath);
                }
            }
        }
        entry.close();
        entry = dir.openNextFile();
    }
    dir.close();
    return results;
}

// Returns the first matching file in a single-file directory (or "" if empty)
String getFirstFile(const char *dirPath, const char *extFilter = "")
{
    std::vector<String> files = getAllFiles(dirPath, extFilter);
    return files.empty() ? "" : files[0];
}

// Reads a text/JSON config file (e.g. /ledcontroller/config) into a String
String readTextFile(const char *filePath)
{
    if (!sdMounted || strlen(filePath) == 0) return "";
    File f = SD.open(filePath, FILE_READ);
    if (!f) return "";
    String content = f.readString();
    f.close();
    return content;
}

static void mkdirRecursive(const char *path)
{
    String fullPath = String(path);
    int start = 0;

    while (start < (int)fullPath.length()) {
        int slash = fullPath.indexOf('/', start + 1);
        if (slash == -1) slash = fullPath.length();

        String current = fullPath.substring(0, slash);
        if (current.length() > 0 && !SD.exists(current)) {
            SD.mkdir(current);
        }
        start = slash;
    }
}

bool writeTextFile(const char *filePath, const String &content)
{
    if (!sdMounted || strlen(filePath) == 0) return false;

    String pathStr = String(filePath);
    int lastSlash = pathStr.lastIndexOf('/');
    if (lastSlash > 0) {
        String dir = pathStr.substring(0, lastSlash);
        if (!SD.exists(dir)) {
            mkdirRecursive(dir.c_str());
        }
    }

    File f = SD.open(filePath, FILE_WRITE);
    if (!f) {
        Serial.printf("[SD] Failed to open for write: %s\n", filePath);
        return false;
    }
    f.print(content);
    f.close();
    return true;
}

#endif