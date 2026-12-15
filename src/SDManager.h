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

static SPIClass sdSPI(VSPI);
static bool sdMounted = false;


bool initSDManager()
{
    sdSPI.begin(SD_SCK, SD_MISO, SD_MOSI, SD_CS);
    if (!SD.begin(SD_CS, sdSPI)) {
        Serial.println("[SD] Mount failed or no card inserted.");
        sdMounted = false;
        return false;
    }

    sdMounted = true;
    Serial.println("[SD] Mounted successfully.");

    return true;
}

bool isSDReady() { return sdMounted; }

// Returns all matching files in a directory (filename-agnostic)
std::vector<String> getAllFiles(const char *dirPath, const char *extFilter = "")
{
    std::vector<String> results;
    if (!sdMounted) return results;

    File dir = SD.open(dirPath);
    if (!dir || !dir.isDirectory()) return results;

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

#endif
