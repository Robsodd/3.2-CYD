#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <TFT_eSPI.h>
#include "driver/rtc_io.h"
#include <Preferences.h>
#include <WebServer.h>
#include <Update.h>
#include <NimBLEDevice.h>
#include <ArduinoJson.h>
#include <time.h>
#include "Audio.h"

#include "SDManager.h"
#include <TJpg_Decoder.h>

#include "Config.h"
#include "webpages.h"
#include "HeaderBar.h"

// --- Include App Modules ---
#include "apps/fishtank/FishTankApp.h"
#include "apps/ledcontroller/LedControllerApp.h"
#include "apps/weather/WeatherApp.h"
#include "apps/football/FootballApp.h"
#include "apps/iris/SystemMonitorApp.h"
#include "apps/calibration/CalibrationApp.h"
#include "apps/radio/RadioApp.h"
#include "apps/header/HeaderSettingsApp.h"
#include "apps/carousel/CarouselApp.h"

Audio *audio = nullptr;
bool isPlayingRadio = false;
bool pendingRadioStart = false;
bool isScreenSleeping = false;
bool fishtank_initialized = false;

// --- Audio Library Diagnostics ---
void audio_info(const char *info) {
  Serial.print("AUDIO INFO: ");
  Serial.println(info);
}

void audio_showstreamtitle(const char *info) {
  Serial.print("NOW PLAYING: ");
  Serial.println(info);
}

#define SPEAKER_PIN 26
#define AUDIO_ENABLE_PIN 4
#define PWM_CHANNEL 0

// --- Screen & Touch Config ---
static const uint16_t screenWidth = 320;
static const uint16_t screenHeight = 240;
int live_calData[4] = {1180, 2880, 160, 5100};

TFT_eSPI tft = TFT_eSPI();

// --- System Variables ---
WebServer server(80);
Preferences preferences;
AppState currentApp = APP_HOME;

bool isBleConnected = false;
bool showStatusBar = true;
String currentBrowserTime = "--:--";
String currentDate = "--/--";
String bleBuffer = "";
uint32_t lastClockUpdate = 0;
uint32_t lastBleDataTime = 0;
int currentParseIndex = -1;
String currentParseNs = "Default";
String adminPassword = "";
String customDeviceName = "CYD-Dashboard";

// --- App Registry ---
struct AppItem {
  AppState id;
  const char *name;
  const char *prefKey;
  bool enabled;
  void (*init)();
  void (*drawIcon)(int cx, int cy, uint16_t col, uint16_t bg);
};

AppItem myApps[] = {
  {APP_FISH_TANK,         "Fish Tank",      "en_fish", true,  nullptr,           draw_fish_icon},
  {APP_LED_CONTROLLER,    "LED Controller", "en_led",  true,  nullptr,           draw_led_icon},
  {APP_WEATHER,           "Live Weather",   "en_wea",  true,  init_weather_app,  draw_weather_icon},
  {APP_FOOTBALL,          "League Table",   "en_ftb",  true,  init_football_app, draw_football_icon},
  {APP_SYSTEM_STATS,      "Sys Monitor",    "en_sys",  true,  init_monitor_app,  draw_monitor_icon},
  {APP_CALIBRATION,       "Calibration",    "en_cal",  true,  nullptr,           draw_cal_icon},
  {APP_RADIO,             "Internet Radio", "en_rad",  true,  nullptr,           draw_radio_icon},
  {APP_HEADER_SETTINGS,   "Header Cfg",     "app_hdr", true,  nullptr,           draw_header_icon},
  {APP_CAROUSEL_SETTINGS, "Carousel",       "en_car",  true,  nullptr,           draw_carousel_icon}
};

const int numApps = sizeof(myApps) / sizeof(myApps[0]);
#include "apps/home/HomeApp.h"

// --- TJpg_Decoder Callback & SD Boot Logo ---
bool tft_output(int16_t x, int16_t y, uint16_t w, uint16_t h, uint16_t *bitmap) {
  if (y >= tft.height()) return false;
  tft.pushImage(x, y, w, h, bitmap);
  return true;
}

void showBootLogo() {
  TJpgDec.setJpgScale(1);
  TJpgDec.setCallback(tft_output);

  if (!isSDReady()) {
    Serial.println("[BOOT] Skipped logo: SD not ready");
    return;
  }

  String logoPath = getFirstFile("/main/images/boot-logo", ".jpg");
  if (logoPath == "") logoPath = getFirstFile("/main/images/boot-logo", ".jpeg");
  if (logoPath == "") {
    Serial.println("[BOOT] No JPEG found in /main/images/boot-logo");
    return;
  }
  if (!logoPath.startsWith("/")) logoPath = "/main/images/boot-logo/" + logoPath;

  uint16_t w = 0, h = 0;
  uint8_t scale = 1;
  if (TJpgDec.getSdJpgSize(&w, &h, logoPath.c_str()) == JDR_OK) {
    while (scale < 8 && ((w / scale) > screenWidth || (h / scale) > screenHeight)) {
      scale *= 2;
    }
  }

  int drawX = (w > 0) ? max(0, ((int)screenWidth - (int)(w / scale)) / 2) : 0;
  int drawY = (h > 0) ? max(0, ((int)screenHeight - (int)(h / scale)) / 2) : 0;

  Serial.printf("[BOOT] Drawing %s (%ux%u, scale 1/%u)\n", logoPath.c_str(), w, h, scale);
  tft.setSwapBytes(true);
  TJpgDec.setJpgScale(scale);
  JRESULT res = TJpgDec.drawSdJpg(drawX, drawY, logoPath.c_str());
  tft.setSwapBytes(false);

  if (res != JDR_OK) {
    Serial.printf("[BOOT] JPEG decode failed (err=%d) - check it is a baseline JPEG\n", (int)res);
  }
}

// --- Audio Beeps ---
void playQuietBeep(int frequency, int volume, int duration) {
  volume = (volume * masterVolume) / 100;
  if (volume <= 0) return;

  digitalWrite(AUDIO_ENABLE_PIN, LOW); // Power the amp

  int halfPeriod = (1000000 / frequency) / 2;
  unsigned long startTime = millis();

  int highVol = 127 + volume;
  int lowVol = 127 - volume;

  while (millis() - startTime < duration) {
    dacWrite(SPEAKER_PIN, highVol);
    delayMicroseconds(halfPeriod);
    dacWrite(SPEAKER_PIN, lowVol);
    delayMicroseconds(halfPeriod);
  }

  dacWrite(SPEAKER_PIN, 0);             // Pull pin to 0V to prevent hum
  digitalWrite(AUDIO_ENABLE_PIN, HIGH); // Mute amp
}

// --- SD Audio Chime Player (Direct-DAC WAV) ---
static void playPcmChunk(const uint8_t *buf, size_t len, uint16_t channels, uint16_t bits,
                         uint32_t sampleRate, uint8_t volumePct,
                         uint32_t startUs, uint32_t &framesPlayed) {
  size_t bytesPerFrame = channels * (bits / 8);
  if (bytesPerFrame == 0) return;

  size_t frames = len / bytesPerFrame;
  for (size_t i = 0; i < frames; i++) {
    const uint8_t *p = buf + (i * bytesPerFrame);
    int32_t sample = 0;

    if (bits == 16) {
      int16_t l = (int16_t)(p[0] | (p[1] << 8));
      if (channels == 2) {
        int16_t r = (int16_t)(p[2] | (p[3] << 8));
        sample = ((int32_t)l + (int32_t)r) / 2;
      } else {
        sample = l;
      }
      sample = ((sample * (int32_t)volumePct) / 100) >> 8;
    } else {
      int32_t l = (int32_t)p[0] - 128;
      if (channels == 2) {
        int32_t r = (int32_t)p[1] - 128;
        sample = (l + r) / 2;
      } else {
        sample = l;
      }
      sample = (sample * (int32_t)volumePct) / 100;
    }

    uint8_t dacVal = (uint8_t)constrain(sample + 128, 0, 255);
    uint32_t targetUs = startUs + (uint32_t)(((uint64_t)framesPlayed * 1000000ULL) / sampleRate);
    while ((int32_t)(micros() - targetUs) < 0) {}

    dacWrite(SPEAKER_PIN, dacVal);
    framesPlayed++;

    if ((framesPlayed & 0x1FF) == 0) yield();
  }
}

bool playSdAudio(const char *dirPath, int volumePct = -1, uint32_t maxDurationMs = 6000) {
  if (volumePct < 0) volumePct = masterVolume;
  if (volumePct == 0) return true; // Muted: skip silently without falling back to beeps
  if (isPlayingRadio || !isSDReady()) return false;

  String filePath = getFirstFile(dirPath, ".wav");
  if (filePath == "") {
    Serial.printf("[AUDIO] No .wav found in %s\n", dirPath);
    return false;
  }
  if (!filePath.startsWith("/")) filePath = String(dirPath) + "/" + filePath;

  File f = SD.open(filePath.c_str(), FILE_READ);
  if (!f) {
    Serial.println("[AUDIO] Failed to open: " + filePath);
    return false;
  }

  // Parse RIFF/WAVE header and locate "fmt " and "data" chunks
  char riff[12];
  if (f.read((uint8_t *)riff, 12) != 12 ||
      memcmp(riff, "RIFF", 4) != 0 || memcmp(riff + 8, "WAVE", 4) != 0) {
    Serial.println("[AUDIO] Not a valid WAV file: " + filePath);
    f.close();
    return false;
  }

  uint16_t audioFormat = 0, channels = 0, blockAlign = 0, bitsPerSample = 0;
  uint32_t sampleRate = 0, byteRate = 0, dataSize = 0;
  bool foundFmt = false, foundData = false;

  while (f.available() >= 8) {
    char id[4];
    uint32_t sz = 0;
    if (f.read((uint8_t *)id, 4) != 4 || f.read((uint8_t *)&sz, 4) != 4) break;

    if (memcmp(id, "fmt ", 4) == 0 && sz >= 16) {
      f.read((uint8_t *)&audioFormat, 2);
      f.read((uint8_t *)&channels, 2);
      f.read((uint8_t *)&sampleRate, 4);
      f.read((uint8_t *)&byteRate, 4);
      f.read((uint8_t *)&blockAlign, 2);
      f.read((uint8_t *)&bitsPerSample, 2);
      if (sz > 16) f.seek(f.position() + (sz - 16));
      foundFmt = true;
    } else if (memcmp(id, "data", 4) == 0) {
      dataSize = sz;
      foundData = true;
      break;
    } else {
      f.seek(f.position() + sz + (sz & 1)); // Skip LIST/INFO/etc. (word-aligned)
    }
  }

  if (!foundFmt || !foundData || audioFormat != 1 || sampleRate == 0 ||
      (channels != 1 && channels != 2) || (bitsPerSample != 8 && bitsPerSample != 16)) {
    Serial.printf("[AUDIO] Unsupported WAV (fmt=%u ch=%u rate=%lu bits=%u)\n",
                  audioFormat, channels, (unsigned long)sampleRate, bitsPerSample);
    f.close();
    return false;
  }

  uint32_t bytesPerFrame = channels * (bitsPerSample / 8);
  uint32_t maxBytes = (uint32_t)(((uint64_t)sampleRate * bytesPerFrame * maxDurationMs) / 1000ULL);
  uint32_t toPlay = min(dataSize, maxBytes);
  toPlay -= (toPlay % bytesPerFrame);

  Serial.printf("[AUDIO] Direct DAC: %s (%lu Hz, %u-bit, %u ch, %lu bytes)\n",
                filePath.c_str(), (unsigned long)sampleRate, bitsPerSample,
                channels, (unsigned long)toPlay);

  // Soft-ramp DAC to mid-rail before unmuting to minimize click
  digitalWrite(AUDIO_ENABLE_PIN, LOW);
  for (int v = 0; v <= 128; v += 4) {
    dacWrite(SPEAKER_PIN, v);
    delayMicroseconds(150);
  }

  uint32_t framesPlayed = 0;
  uint32_t startMs = millis();

  // Short chimes (<= 32 KB): buffer fully in RAM for clean timing
  if (toPlay <= 32768 && ESP.getMaxAllocHeap() > toPlay + 16384) {
    uint8_t *pcmBuf = (uint8_t *)malloc(toPlay);
    if (pcmBuf) {
      size_t got = f.read(pcmBuf, toPlay);
      f.close();
      playPcmChunk(pcmBuf, got, channels, bitsPerSample, sampleRate, volumePct, micros(), framesPlayed);
      free(pcmBuf);
    } else {
      f.close();
    }
  } else {
    // Longer WAVs: stream in 2 KB chunks
    uint8_t chunk[2048];
    size_t chunkCap = sizeof(chunk) - (sizeof(chunk) % bytesPerFrame);
    uint32_t remaining = toPlay;
    while (remaining > 0) {
      size_t want = min((uint32_t)chunkCap, remaining);
      size_t got = f.read(chunk, want);
      if (got == 0) break;
      uint32_t chunkFrames = 0;
      playPcmChunk(chunk, got, channels, bitsPerSample, sampleRate, volumePct, micros(), chunkFrames);
      framesPlayed += chunkFrames;
      remaining -= got;
    }
    f.close();
  }

  // Soft-ramp back to 0V and mute amp
  for (int v = 128; v >= 0; v -= 4) {
    dacWrite(SPEAKER_PIN, v);
    delayMicroseconds(150);
  }
  dacWrite(SPEAKER_PIN, 0);
  digitalWrite(AUDIO_ENABLE_PIN, HIGH);

  Serial.printf("[AUDIO] Done in %lu ms (%lu frames)\n",
                (unsigned long)(millis() - startMs), (unsigned long)framesPlayed);
  return framesPlayed > 0;
}

void playStartupSound() {
  if (playSdAudio("/main/audio/startup")) return;

  playQuietBeep(1046, 30, 150);
  playQuietBeep(1318, 30, 150);
  playQuietBeep(1567, 30, 200);
}

void playErrorSound() {
  playQuietBeep(150, 30, 200);
  delay(50);
  playQuietBeep(150, 30, 250);
}

// --- Web Server & OTA ---
void init_web_server() {
  preferences.begin("rainbow", false);
  adminPassword = preferences.getString("adminPwd", "");
  String wifiSsid = preferences.getString("ssid", "");
  String wifiPass = preferences.getString("pass", "");
  preferences.end();

  if (adminPassword == "" || wifiSsid == "") {
    // --- FIRST BOOT SETUP MODE ---
    Serial.println("Entering Setup Mode (AP)");
    WiFi.mode(WIFI_AP);
    WiFi.softAP("CYD-Dashboard-Setup");

    server.on("/", HTTP_GET, []() {
      server.send(200, "text/html", setupHTML);
    });

    server.on("/save", HTTP_POST, []() {
      if (server.hasArg("pwd")) {
        preferences.begin("rainbow", false);
        preferences.putString("adminPwd", server.arg("pwd"));
        preferences.putString("devName", server.arg("devName"));
        if (server.hasArg("ssid")) preferences.putString("ssid", server.arg("ssid"));
        if (server.hasArg("pass")) preferences.putString("pass", server.arg("pass"));

        if (server.hasArg("team") && server.arg("team") != "") {
          preferences.putString("favTeam", server.arg("team"));
          preferences.putString("tableData", "");
        }
        if (server.hasArg("league")) {
          preferences.putString("favLeague", server.arg("league"));
          preferences.putString("tableData", "");
        }

        preferences.putBool("en_fish", server.hasArg("en_fish"));
        preferences.putBool("en_led", server.hasArg("en_led"));
        preferences.putBool("en_wea", server.hasArg("en_wea"));
        preferences.putBool("en_ftb", server.hasArg("en_ftb"));
        preferences.putBool("en_sys", server.hasArg("en_sys"));
        preferences.putBool("en_sum", server.hasArg("en_sum"));
        preferences.end();

        server.send(200, "text/plain", "Settings saved! Rebooting...");
        delay(2000);
        ESP.restart();
      } else {
        server.send(400, "text/plain", "Missing form data.");
      }
    });
  } else {
    // --- NORMAL BOOT: RETRY WI-FI ONLY IF NOT ALREADY CONNECTED ---
    if (WiFi.status() != WL_CONNECTED) {
      Serial.print("Connecting to Wi-Fi: ");
      Serial.println(wifiSsid);
      WiFi.mode(WIFI_STA);
      WiFi.begin(wifiSsid.c_str(), wifiPass.c_str());

      int attempts = 0;
      while (WiFi.status() != WL_CONNECTED && attempts < 20) {
        delay(500);
        Serial.print(".");
        attempts++;
      }
    }
    esp_wifi_set_ps(WIFI_PS_MIN_MODEM);

    if (WiFi.status() == WL_CONNECTED) {
      Serial.println("\nConnected to Wi-Fi!");
      Serial.print("IMPORTANT - Your CYD IP Address is: ");
      Serial.println(WiFi.localIP());

      configTzTime("GMT0BST,M3.5.0/1,M10.5.0", "pool.ntp.org");
    } else {
      Serial.println("\nFailed to connect to Wi-Fi. It will keep trying in the background.");
    }

    // --- NORMAL / OTA UPDATE MODE ---
    server.on("/", HTTP_GET, []() {
      if (!server.authenticate("admin", adminPassword.c_str())) return server.requestAuthentication();
      server.send(200, "text/html", dashboardHTML);
    });

    server.on("/updateSettings", HTTP_POST, []() {
      if (!server.authenticate("admin", adminPassword.c_str())) return server.requestAuthentication();

      preferences.begin("rainbow", false);

      if (server.hasArg("team") && server.arg("team") != "") {
        preferences.putString("favTeam", server.arg("team"));
        preferences.putString("tableData", "");
      }
      if (server.hasArg("league")) {
        preferences.putString("favLeague", server.arg("league"));
        preferences.putString("tableData", "");
      }

      preferences.putBool("en_fish", server.hasArg("en_fish"));
      preferences.putBool("en_led", server.hasArg("en_led"));
      preferences.putBool("en_wea", server.hasArg("en_wea"));
      preferences.putBool("en_ftb", server.hasArg("en_ftb"));
      preferences.putBool("en_sys", server.hasArg("en_sys"));
      preferences.putBool("en_sum", server.hasArg("en_sum"));
      preferences.end();

      server.send(200, "text/plain", "Settings Updated! Rebooting...");
      delay(2000);
      ESP.restart();
    });

    server.on(
      "/update", HTTP_POST,
      []() {
        if (!server.authenticate("admin", adminPassword.c_str())) return server.requestAuthentication();
        server.sendHeader("Connection", "close");
        server.send(200, "text/plain", (Update.hasError()) ? "Update Failed." : "Success! Rebooting...");
        delay(2000);
        ESP.restart();
      },
      []() {
        HTTPUpload &upload = server.upload();
        if (upload.status == UPLOAD_FILE_START) {
          if (!Update.begin(UPDATE_SIZE_UNKNOWN)) { Update.printError(Serial); }
        } else if (upload.status == UPLOAD_FILE_WRITE) {
          if (Update.write(upload.buf, upload.currentSize) != upload.currentSize) { Update.printError(Serial); }
        } else if (upload.status == UPLOAD_FILE_END) {
          Update.end(true);
        }
      });
  }

  server.begin();
  Serial.println("Web server started successfully!");
}

// --- Shared Status Bar ---
void drawStatusBar(TFT_eSprite &spr) {
  if (!showStatusBar) return;
  spr.fillRect(0, 0, 320, 20, tft.color565(15, 15, 15));
  spr.drawLine(0, 20, 320, 20, tft.color565(50, 50, 50));

  spr.setTextSize(1);
  spr.setTextColor(TFT_WHITE);
  spr.drawCentreString(currentBrowserTime, 160, 6, 1);

  if (WiFi.status() == WL_CONNECTED) {
    spr.setTextColor(tft.color565(0, 255, 0));
    spr.drawString("WIFI", 285, 6, 1);
  } else {
    spr.setTextColor(tft.color565(150, 150, 150));
    spr.drawString("NO-WIFI", 270, 6, 1);
  }
}

// --- Touch Helper ---
bool get_mapped_touch(int16_t &outX, int16_t &outY) {
  uint16_t dummyX, dummyY;
  if (!tft.getTouch(&dummyX, &dummyY)) return false;

  uint16_t touchX, touchY;
  tft.getTouchRaw(&touchX, &touchY);

  uint16_t temp = touchX;
  touchX = touchY;
  touchY = temp;

  outX = map(touchX, live_calData[0], live_calData[1], screenWidth, 0);
  outY = map(touchY, live_calData[2], live_calData[3], 0, screenHeight);

  if (outX < 0) outX = 0;
  if (outX > screenWidth) outX = screenWidth;
  if (outY < 0) outY = 0;
  if (outY > screenHeight) outY = screenHeight;

  // Pause carousel on any user tap (except the header carousel pill itself)
  carouselCheckUserTouch(outX, outY);

  return true;
}

// --- BLE String Parsing & Callbacks ---
String splitString(String data, char separator, int index) {
  int found = 0;
  int strIndex[] = {0, -1};
  int maxIndex = data.length() - 1;

  for (int i = 0; i <= maxIndex && found <= index; i++) {
    if (data.charAt(i) == separator || i == maxIndex) {
      found++;
      strIndex[0] = strIndex[1] + 1;
      strIndex[1] = (i == maxIndex) ? i + 1 : i;
    }
  }
  return found > index ? data.substring(strIndex[0], strIndex[1]) : "";
}

uint16_t hexToRGB565(String hex) {
  long number = strtol(hex.c_str(), NULL, 16);
  int r = (number >> 16) & 0xFF;
  int g = (number >> 8) & 0xFF;
  int b = number & 0xFF;
  return tft.color565(r, g, b);
}

void processBleData(String data) {
  if (data.startsWith("Z|")) {
    String newTime = data.substring(2);
    if (newTime != currentBrowserTime) {
      currentBrowserTime = newTime;
      updateBrightness();
    }
    lastBleDataTime = millis();
    return;
  }

  if (data.startsWith("T|")) {
    String title = splitString(data, '|', 1);
    String colorHex = splitString(data, '|', 2);
    String hidden = splitString(data, '|', 3);

    uint16_t titleColor = hexToRGB565(colorHex);
    int hiddenCount = hidden.toInt();
    currentParseIndex = -1;
    currentParseNs = "Default";

    for (int i = 0; i < monitorInstances.size(); i++) {
      if (monitorInstances[i].name == title) {
        currentParseIndex = i;
        monitorInstances[i].color = titleColor;
        monitorInstances[i].hiddenAlerts = hiddenCount;
        monitorInstances[i].updatedThisCycle = true;
        break;
      }
    }

    if (currentParseIndex == -1) {
      IrisInstance newInst;
      newInst.name = title;
      newInst.color = titleColor;
      newInst.hiddenAlerts = hiddenCount;
      newInst.updatedThisCycle = true;
      monitorInstances.push_back(newInst);
      currentParseIndex = monitorInstances.size() - 1;
    }
    return;
  }

  if (data.startsWith("N|")) {
    currentParseNs = data.substring(2);
    if (currentParseNs == "") currentParseNs = "Default";
    return;
  }

  if (data.startsWith("C|")) {
    String compName = splitString(data, '|', 1);
    int statusCode  = splitString(data, '|', 2).toInt();

    if (currentParseIndex != -1) {
      String instName = monitorInstances[currentParseIndex].name;
      bool updated = false;

      for (auto &comp : monitorInstances[currentParseIndex].components) {
        if (comp.name == compName && comp.ns == currentParseNs) {
          if (comp.status != statusCode) {
            if (comp.ignoreUntil == IGNORE_PERMANENT) {
              removePermIgnore(instName, comp.ns, comp.name);
            }
            comp.status = statusCode;
            comp.ignoreUntil = 0;
            comp.ignoredStatus = -1;
          }
          comp.updatedThisCycle = true;
          updated = true;
          break;
        }
      }

      if (!updated) {
        IrisComponent newComp;
        newComp.name = compName;
        newComp.ns = currentParseNs;
        newComp.status = statusCode;
        newComp.updatedThisCycle = true;
        newComp.ignoreUntil = 0;
        newComp.ignoredStatus = -1;
        applyPermIgnoreIfSaved(instName, newComp);
        monitorInstances[currentParseIndex].components.push_back(newComp);
      }
    }
    return;
  }
}

class MyCallbacks : public NimBLECharacteristicCallbacks {
  void onWrite(NimBLECharacteristic *pCharacteristic, NimBLEConnInfo &connInfo) override {
    std::string rxValue = pCharacteristic->getValue();
    if (rxValue.length() > 0) {
      bleBuffer += rxValue.c_str();
    }
  }
};

class MyServerCallbacks : public NimBLEServerCallbacks {
  void onConnect(NimBLEServer *pServer, NimBLEConnInfo &connInfo) override {
    isBleConnected = true;
    bleBuffer = "";
    pServer->updateConnParams(connInfo.getConnHandle(), 24, 48, 0, 60);
  }
  void onDisconnect(NimBLEServer *pServer, NimBLEConnInfo &connInfo, int reason) override {
    isBleConnected = false;
    bleBuffer = "";
    NimBLEDevice::startAdvertising();
  }
};

void startBLEServer() {
  NimBLEDevice::init(customDeviceName.c_str());
  NimBLEServer *pServer = NimBLEDevice::createServer();
  pServer->setCallbacks(new MyServerCallbacks());

  NimBLEService *pService = pServer->createService(SERVICE_UUID);
  NimBLECharacteristic *pCharacteristic = pService->createCharacteristic(
    CHARACTERISTIC_UUID,
    NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::NOTIFY);
  pCharacteristic->setCallbacks(new MyCallbacks());
  pService->start();

  NimBLEAdvertising *pAdvertising = NimBLEDevice::getAdvertising();
  pAdvertising->addServiceUUID(SERVICE_UUID);
  pAdvertising->start();
  Serial.printf("[BLE] Advertising as '%s'\n", customDeviceName.c_str());
}

void restartBleAdvertising() {
  if (isBleConnected) return;
  NimBLEAdvertising *pAdv = NimBLEDevice::getAdvertising();
  if (pAdv) {
    pAdv->stop();
    delay(50);
    pAdv->start();
    Serial.println("[BLE] Advertising restarted from Home screen");
  }
}

// --- Dynamic Brightness Engine ---
int timeToMins(String timeStr) {
  if (timeStr.length() < 5 || timeStr.indexOf(':') == -1) return -1;
  int h = timeStr.substring(0, 2).toInt();
  int m = timeStr.substring(3, 5).toInt();
  return (h * 60) + m;
}

void updateBrightness() {
  if (isScreenSleeping) return;

  if (!autoBrightness) {
    currentAppliedBrightness = constrain(manualBrightness, 10, 255);
    analogWrite(BACKLIGHT_PIN, currentAppliedBrightness);
    return;
  }

  // Auto mode: sunrise/sunset schedule (defaults to full brightness until time/weather arrive)
  if (!currentWeatherData.valid || currentBrowserTime == "--:--") {
    currentAppliedBrightness = 255;
    analogWrite(BACKLIGHT_PIN, currentAppliedBrightness);
    return;
  }

  int currMins = timeToMins(currentBrowserTime);
  int srMins   = timeToMins(currentWeatherData.sunrise);
  int ssMins   = timeToMins(currentWeatherData.sunset);
  if (currMins < 0 || srMins < 0 || ssMins < 0) return;

  currentAppliedBrightness = (currMins > srMins + 60 && currMins < ssMins - 60) ? 255 : 10;
  analogWrite(BACKLIGHT_PIN, currentAppliedBrightness);
}

// --- Central App Screen Reset Helper ---
void resetAppScreen(AppState app) {
  switch (app) {
    case APP_HOME:
      homeScreenLoaded = false;
      break;
    case APP_FISH_TANK:
      deinit_fish_app();
      fishtank_initialized = false;
      break;
    case APP_WEATHER:
      deinit_weather_app();
      break;
    case APP_FOOTBALL:
      reset_football_screen();
      break;
    case APP_LED_CONTROLLER:
      reset_led_screen();
      break;
    case APP_SYSTEM_STATS:
      is_sysmon_loaded = false;
      break;
    case APP_RADIO:
      radio_initialized = false;
      break;
    case APP_HEADER_SETTINGS:
      reset_header_settings_screen();
      break;
    case APP_CAROUSEL_SETTINGS:
      carouselSettingsDrawn = false;
      break;
    case APP_PHOTO_VIEWER:
      photoScreenDrawn = false;
      break;
    default:
      break;
  }
}

void forceRedrawCurrentApp() {
  resetAppScreen(currentApp);
}

void setup() {
  Serial.begin(115200);
  delay(1000);
  Serial.println("\n=== NEW TFT_eSPI FIRMWARE BOOTING ===");

  // 1. Display, Saved Brightness, SD Card & Boot Logo
  rtc_gpio_deinit((gpio_num_t)27);
  pinMode(BACKLIGHT_PIN, OUTPUT);
  loadQuickControlsConfig();
  updateBrightness();

  Serial.println("[1] Starting TFT_eSPI & Boot Logo...");
  tft.begin();
  tft.setRotation(5);
  tft.fillScreen(TFT_BLACK);
  uint16_t dummyCal[5] = {0, 4095, 0, 4095, 0};
  tft.setTouch(dummyCal);

  initSDManager();
  showBootLogo();

  // 2. Startup Audio (Direct-DAC WAV with beep fallback)
  pinMode(AUDIO_ENABLE_PIN, OUTPUT);
  digitalWrite(AUDIO_ENABLE_PIN, HIGH);
  playStartupSound();
  Serial.println("[2] Audio init done");

  // 3. Load NVS Preferences & Close Before Wi-Fi Init
  preferences.begin("rainbow", false);
  adminPassword    = preferences.getString("adminPwd", "");
  customDeviceName = preferences.getString("devName", "CYD-Dashboard");
  showStatusBar    = preferences.getBool("st_bar", true);
  String wifiSsid  = preferences.getString("ssid", "");
  String wifiPass  = preferences.getString("pass", "");

  bool isCalibrated = preferences.getBool("is_cal", false);
  live_calData[0]   = preferences.getInt("cal_x0", 1180);
  live_calData[1]   = preferences.getInt("cal_x1", 2880);
  live_calData[2]   = preferences.getInt("cal_y0", 160);
  live_calData[3]   = preferences.getInt("cal_y1", 5100);

  int savedApp = preferences.getInt("last_app", (int)APP_HOME);
  for (int i = 0; i < numApps; i++) {
    myApps[i].enabled = preferences.getBool(myApps[i].prefKey, myApps[i].enabled);
  }
  preferences.end();

  Serial.printf("[3] Prefs loaded. SSID: '%s' | FreeHeap=%u\n",
                wifiSsid.c_str(), ESP.getFreeHeap());

  // 4. Wi-Fi Connection (skipped on blank NVS so AP setup starts immediately)
  if (wifiSsid.length() > 0) {
    WiFi.mode(WIFI_STA);
    WiFi.begin(wifiSsid.c_str(), wifiPass.c_str());

    int attempts = 0;
    while (WiFi.status() != WL_CONNECTED && attempts < 20) {
      delay(500);
      Serial.print(".");
      attempts++;
    }
    Serial.println(WiFi.status() == WL_CONNECTED ? "\n[4] Wi-Fi connected" : "\n[4] Wi-Fi timed out");
  } else {
    Serial.println("[4] No Wi-Fi SSID saved; skipping STA connect");
  }

  // 5. Restore Starting App
  if (!isCalibrated) {
    currentApp = APP_CALIBRATION;
  } else if (savedApp == (int)APP_CALIBRATION ||
             savedApp == (int)APP_RADIO ||
             savedApp == (int)APP_PHOTO_VIEWER ||
             savedApp == (int)APP_SUMMARY_MONITOR) {
    currentApp = APP_HOME;
  } else {
    currentApp = (AppState)savedApp;
  }
  Serial.printf("[5] isCalibrated=%d -> Starting currentApp=%d\n", isCalibrated, (int)currentApp);

  // 6. Run Enabled App Initializers
  Serial.println("[6] Running App Boot Sequences...");
  for (int i = 0; i < numApps; i++) {
    if (myApps[i].enabled && myApps[i].init != nullptr) {
      Serial.printf("    -> Booting app: %s\n", myApps[i].name);
      myApps[i].init();
    }
  }
  Serial.println("[7] App boot sequences complete.");

  // 7. Configs, BLE & Web Server
  loadHeaderConfig();
  loadCarouselConfig();
  startBLEServer();
  init_web_server();

  Serial.println("[8] Web server started. Entering loop()...");
}

void checkLongPressCalibration()
{
  static uint32_t touchStartMs = 0;
  static bool isHolding = false;

  if (currentApp == APP_CALIBRATION || isPlayingRadio || quickControlsOpen)
  {
    isHolding = false;
    return;
  }

  uint16_t rx, ry;
  if (tft.getTouch(&rx, &ry))
  {
    if (!isHolding)
    {
      isHolding = true;
      touchStartMs = millis();
    }
    else if (millis() - touchStartMs >= 5000)
    {
      Serial.println("5s long press detected -> Opening Calibration");

      // Clean up active app sprites/state before switching
      carouselActive = false;
      resetAppScreen(currentApp);

      // Prompt user to let go so the held touch doesn't tap the first crosshair
      tft.fillScreen(TFT_BLACK);
      tft.setTextColor(TFT_YELLOW, TFT_BLACK);
      tft.setTextDatum(MC_DATUM);
      tft.drawString("Release to calibrate...", 160, 120, 2);

      while (tft.getTouch(&rx, &ry))
      {
        delay(20);
      }
      delay(200);

      isHolding = false;
      currentApp = APP_CALIBRATION;
    }
  }
  else
  {
    isHolding = false;
  }
}

void loop() {
  static uint32_t lastHeartbeat = 0;
  if (millis() - lastHeartbeat > 2000) {
    lastHeartbeat = millis();
    Serial.printf("[LOOP] Alive | currentApp=%d | freeHeap=%u\n", (int)currentApp, ESP.getFreeHeap());
  }

  if (pendingRadioStart) {
    Serial.println("Sleeping Display & Starting Radio...");
    carouselActive = false;
    deinit_fish_app(); // Free ~65KB sprite heap for audio stream
    fishtank_initialized = false;

    analogWrite(BACKLIGHT_PIN, 0);
    isScreenSleeping = true;
    pendingRadioStart = false;

    if (audio == nullptr) {
      audio = new Audio(true, I2S_DAC_CHANNEL_BOTH_EN);
    }

    audio->forceMono(true);
    audio->setVolume((masterVolume * 21 + 50) / 100);
    digitalWrite(AUDIO_ENABLE_PIN, LOW);

    Serial.println("Connecting to BBC Radio 4 FM...");
    audio->connecttohost("http://192.168.1.97:8090/bbc.mp3");
    isPlayingRadio = true;
    Serial.println("Connected to BBC Radio 4 FM! Audio is now playing...");
  }

  if (isPlayingRadio) {
    if (audio) { audio->loop(); }

    static uint32_t lastTouchCheck = 0;
    if (millis() - lastTouchCheck > 300) {
      lastTouchCheck = millis();

      int16_t tx, ty;
      if (get_mapped_touch(tx, ty)) {
        Serial.println("Tap detected! Waking up display...");
        digitalWrite(AUDIO_ENABLE_PIN, HIGH);

        if (audio) {
          audio->stopSong();
          delete audio;
          audio = nullptr;
        }
        isPlayingRadio = false;

        isScreenSleeping = false;
        updateBrightness();
        delay(300);
      }
    }
    delay(1);
    return;
  }

  checkLongPressCalibration();

  // 1. Process BLE Payloads
  if (bleBuffer.indexOf('#') != -1) {
    int endPos = bleBuffer.indexOf('#');
    String command = bleBuffer.substring(0, endPos);
    bleBuffer = bleBuffer.substring(endPos + 1);
    processBleData(command);
  }

  // 2. Real-Time Clock Sync Check
  if (WiFi.status() == WL_CONNECTED && millis() - lastClockUpdate > 10000) {
    lastClockUpdate = millis();
    struct tm timeinfo;
    if (getLocalTime(&timeinfo, 0)) {
      char timeStr[6];
      strftime(timeStr, sizeof(timeStr), "%H:%M", &timeinfo);
      currentBrowserTime = String(timeStr);
      updateBrightness();

      update_fishtank_time(timeinfo.tm_hour, timeinfo.tm_min);
    }
  }

  // 2a. Quick Controls Popup Overlay (Brightness & Audio Sliders)
  if (quickControlsOpen) {
    run_quick_controls_popup();
    server.handleClient();
    delay(4);
    return;
  }

  // 2b. Carousel Auto-Advance Tick
  run_carousel_tick();

  // Track app transitions & reset screen-loaded flags cleanly
  static AppState lastApp = APP_CALIBRATION;
  if (currentApp != lastApp) {
    resetAppScreen(lastApp);
    if (currentApp == APP_HOME) homeScreenLoaded = false;

    // Persist the new screen (skip calibration, radio, photo viewer, and carousel auto-switches)
    if (!carouselActive &&
        currentApp != APP_CALIBRATION &&
        currentApp != APP_RADIO &&
        currentApp != APP_PHOTO_VIEWER) {
      preferences.begin("rainbow", false);
      preferences.putInt("last_app", (int)currentApp);
      preferences.end();
    }

    lastApp = currentApp;
  }

  // 3. State Machine Routing
  switch (currentApp) {
    case APP_HOME:
      run_home_app();
      break;
    case APP_FISH_TANK:
      if (!fishtank_initialized) {
        init_fish_app(currentBrowserTime);
        fishtank_initialized = true;
      }
      run_fish_app();
      break;
    case APP_LED_CONTROLLER:
      run_led_app();
      break;
    case APP_WEATHER:
      run_weather_app();
      break;
    case APP_FOOTBALL:
      run_football_app();
      break;
    case APP_SYSTEM_STATS:
      run_monitor_app();
      break;
    case APP_RADIO:
      run_radio_app();
      break;
    case APP_CALIBRATION:
      run_calibration_app();
      break;
    case APP_HEADER_SETTINGS:
      run_header_settings_app();
      break;
    case APP_CAROUSEL_SETTINGS:
      run_carousel_settings_app();
      break;
    case APP_PHOTO_VIEWER:
      run_photo_viewer_app();
      break;
    default:
      currentApp = APP_HOME;
      break;
  }

  server.handleClient();
  delay(4);
}