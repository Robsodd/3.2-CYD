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

#include "HeaderBar.h"
#include "SDManager.h"
#include "Config.h"
#include "webpages.h"

// --- Include App Modules ---
#include "apps/fishtank/FishTankApp.h"
#include "apps/ledcontroller/LedControllerApp.h"
#include "apps/weather/WeatherApp.h"
#include "apps/football/FootballApp.h"
#include "apps/iris/SystemMonitorApp.h"
#include "apps/iris/SummaryMonitorApp.h"
#include "apps/calibration/CalibrationApp.h"
#include "apps/radio/RadioApp.h"
#include "apps/header/HeaderSettingsApp.h"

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
};

AppItem myApps[] = {
  {APP_FISH_TANK,       "Fish Tank",      "en_fish", true,  nullptr},
  {APP_LED_CONTROLLER,  "LED Controller", "en_led",  true,  nullptr},
  {APP_WEATHER,         "Live Weather",   "en_wea",  true,  init_weather_app},
  {APP_FOOTBALL,        "League Table",   "en_ftb",  true,  init_football_app},
  {APP_SYSTEM_STATS,    "Sys Monitor",    "en_sys",  true,  init_monitor_app},
  {APP_CALIBRATION,     "Calibration",    "en_cal",  true,  nullptr},
  {APP_RADIO,           "Internet Radio", "en_rad",  true,  nullptr},
  {APP_HEADER_SETTINGS, "Header Cfg",     "app_hdr", true,  nullptr}
};

const int numApps = sizeof(myApps) / sizeof(myApps[0]);
#include "apps/home/HomeApp.h"

// --- Audio Beeps ---
void playQuietBeep(int frequency, int volume, int duration) {
  digitalWrite(AUDIO_ENABLE_PIN, LOW); // Power the amp

  int halfPeriod = (1000000 / frequency) / 2;
  unsigned long startTime = millis();

  int highVol = 127 + volume;
  int lowVol = 127 - volume;

  while (millis() - startTime < duration) {
    dacWrite(26, highVol);
    delayMicroseconds(halfPeriod);
    dacWrite(26, lowVol);
    delayMicroseconds(halfPeriod);
  }

  dacWrite(26, 0);                     // Pull pin to 0V to prevent hum
  digitalWrite(AUDIO_ENABLE_PIN, HIGH); // Mute amp
}

void playStartupSound() {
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
    // --- NORMAL BOOT: CONNECT TO HOME WI-FI ---
    Serial.print("Connecting to Wi-Fi: ");
    Serial.println(wifiSsid);

    WiFi.mode(WIFI_STA);
    WiFi.begin(wifiSsid.c_str(), wifiPass.c_str());
    esp_wifi_set_ps(WIFI_PS_MIN_MODEM);

    int attempts = 0;
    while (WiFi.status() != WL_CONNECTED && attempts < 20) {
      delay(500);
      Serial.print(".");
      attempts++;
    }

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
    currentBrowserTime = data.substring(2);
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
  if (!currentWeatherData.valid || currentBrowserTime == "--:--") {
    analogWrite(BACKLIGHT_PIN, 255);
    return;
  }
  int currMins = timeToMins(currentBrowserTime);
  int srMins = timeToMins(currentWeatherData.sunrise);
  int ssMins = timeToMins(currentWeatherData.sunset);

  if (currMins < 0 || srMins < 0 || ssMins < 0) return;
  int targetB = (currMins > srMins + 60 && currMins < ssMins - 60) ? 255 : 10;
  analogWrite(BACKLIGHT_PIN, targetB);
}

void setup() {
  Serial.begin(115200);
  delay(1000);
  Serial.println("\n=== NEW TFT_eSPI FIRMWARE BOOTING ===");
  initSDManager();
  pinMode(AUDIO_ENABLE_PIN, OUTPUT);
  digitalWrite(AUDIO_ENABLE_PIN, HIGH);
  playStartupSound();
  Serial.println("[1] Audio init done");

  preferences.begin("rainbow", false);
  adminPassword = preferences.getString("adminPwd", "");
  customDeviceName = preferences.getString("devName", "CYD-Dashboard");
  showStatusBar = preferences.getBool("st_bar", true);
  String wifiSsid = preferences.getString("ssid", "");
  String wifiPass = preferences.getString("pass", "");
  Serial.printf("[2] Prefs loaded. SSID: '%s'\n", wifiSsid.c_str());

  WiFi.mode(WIFI_STA);
  WiFi.begin(wifiSsid.c_str(), wifiPass.c_str());

  int attempts = 0;
  while (WiFi.status() != WL_CONNECTED && attempts < 20) {
    delay(500);
    Serial.print(".");
    attempts++;
  }
  Serial.println(WiFi.status() == WL_CONNECTED ? "\n[3] Wi-Fi connected" : "\n[3] Wi-Fi timed out");

  bool isCalibrated = preferences.getBool("is_cal", false);
  live_calData[0] = preferences.getInt("cal_x0", 1180);
  live_calData[1] = preferences.getInt("cal_x1", 2880);
  live_calData[2] = preferences.getInt("cal_y0", 160);
  live_calData[3] = preferences.getInt("cal_y1", 5100);

  int savedApp = preferences.getInt("last_app", (int)APP_HOME);
  for (int i = 0; i < numApps; i++) {
    myApps[i].enabled = preferences.getBool(myApps[i].prefKey, myApps[i].enabled);
  }
  preferences.end();

  if (!isCalibrated) {
    currentApp = APP_CALIBRATION;
  } else if (savedApp == (int)APP_CALIBRATION || savedApp == (int)APP_RADIO) {
    currentApp = APP_HOME; // Avoid booting straight into calibration or radio
  } else {
    currentApp = (AppState)savedApp;
  }
  Serial.printf("[4] isCalibrated=%d -> Starting currentApp=%d\n", isCalibrated, (int)currentApp);

  rtc_gpio_deinit((gpio_num_t)27);
  pinMode(BACKLIGHT_PIN, OUTPUT);
  analogWrite(BACKLIGHT_PIN, 255);

  Serial.println("[5] Starting TFT_eSPI...");
  tft.begin();
  tft.setRotation(5);
  tft.fillScreen(TFT_RED);   // Quick visual test: screen MUST flash red here
  delay(300);
  tft.fillScreen(TFT_BLACK);
  uint16_t dummyCal[5] = {0, 4095, 0, 4095, 0};
  tft.setTouch(dummyCal);
  Serial.println("[6] TFT init done (should have flashed RED then BLACK)");

  Serial.println("[7] Running App Boot Sequences...");
  for (int i = 0; i < numApps; i++) {
    if (myApps[i].enabled && myApps[i].init != nullptr) {
      Serial.printf("    -> Booting app: %s\n", myApps[i].name);
      myApps[i].init();
    }
  }
  Serial.println("[8] App boot sequences complete.");
  loadHeaderConfig();
  startBLEServer();

  init_web_server();
  Serial.println("[9] Web server started. Entering loop()...");
  //playErrorSound();
}

void checkLongPressCalibration()
{
  static uint32_t touchStartMs = 0;
  static bool isHolding = false;

  if (currentApp == APP_CALIBRATION || isPlayingRadio)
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

      // Clean up any active app sprites/state before switching
      if (currentApp == APP_FISH_TANK)
      {
        deinit_fish_app();
        fishtank_initialized = false;
      }
      else if (currentApp == APP_WEATHER)
      {
        deinit_weather_app();
      }
      homeScreenLoaded = false;
      radio_initialized = false;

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
    analogWrite(BACKLIGHT_PIN, 0);
    isScreenSleeping = true;
    pendingRadioStart = false;

    if (audio == nullptr) {
      audio = new Audio(true, I2S_DAC_CHANNEL_BOTH_EN);
    }

    audio->forceMono(true);
    audio->setVolume(15);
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

        analogWrite(BACKLIGHT_PIN, 255);
        isScreenSleeping = false;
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
  static AppState lastApp = APP_CALIBRATION;
  if (currentApp != lastApp) {
    if (currentApp == APP_HOME) homeScreenLoaded = false;

    // Persist the new screen (skip calibration & radio)
    if (currentApp != APP_CALIBRATION && currentApp != APP_RADIO) {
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
    case APP_SUMMARY_MONITOR:
      run_summary_app();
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
  }

  server.handleClient();
  delay(4);
}
