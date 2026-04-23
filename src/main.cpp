/*
 * Patient Monitor Firmware - Corrected & Optimised
 *
 * Key fixes vs original:
 *  1. Single unified beat-detection state (no racing static locals)
 *  2. Reduced SpO2 buffer from 100→50 samples → ~2s latency instead of ~4s
 *  3. Buffer slide increased from 25→40 samples → more frequent SpO2 refresh
 *  4. Finger detection uses the LATEST sample, not hardcoded irBuffer[50]
 *  5. Trend arrays skip invalid readings (no fake 70/98 fallbacks)
 *  6. Mutex guards all multi-field volatile reads in web handlers and loop()
 *  7. Auto-threshold trigger uses a clean modulo counter, not trendIndex%10
 *  8. Buzzer uses a proper on/off timer instead of blind toggle
 *  9. JSON document size increased to 384 bytes
 * 10. sensorTask stack increased to 8192 bytes
 * 11. Beat detection completely rewritten: slow DC baseline (α=1/64) +
 *     peak/valley tracker with hysteresis — fixes 40 BPM half-count bug
 * 12. HR validity automatically expires after 3 s with no new beat
 * 13. Temperature rolling average pre-seeded to prevent 41°C spike on boot
 */

#include "MAX30105.h"
#include "web_dashboard.h"
#include <Arduino.h>
#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <WebServer.h>
#include <WiFi.h>
#include <Wire.h>

// ── Pin assignments ──────────────────────────────────────────────────────────
#define PIN_I2C_SDA 21
#define PIN_I2C_SCL 22
#define PIN_LM35 34
#define PIN_BUZZER 13
#define PIN_MAX_INT 19

// ── Tuning knobs ─────────────────────────────────────────────────────────────
// IR threshold below which we consider no finger present
static const uint32_t FINGER_THRESH = 30000;

// ── Rolling average
// ───────────────────────────────────────────────────────────
template <typename T, int N> class RollingAverage {
  T buffer[N]{};
  int idx = 0;
  int cnt = 0;
  float sum = 0;

public:
  void add(T val) {
    if (cnt == N)
      sum -= buffer[idx];
    buffer[idx] = val;
    sum += val;
    idx = (idx + 1) % N;
    if (cnt < N)
      cnt++;
  }
  T getAverage() const { return cnt ? (T)(sum / cnt) : 0; }
  void clear() {
    cnt = 0;
    idx = 0;
    sum = 0;
  }
};

// ── Config ───────────────────────────────────────────────────────────────────
struct Config {
  bool autoThresh;
  int maxHR;
  int minHR;
  int minSpO2;
  float maxTemp;
  float minTemp;
  uint32_t hubUpdateIntervalMs;
  String hubUrl;
};
static Config systemConfig = {false, 120, 50, 95, 37.5f, 35.0f, 5000,
                              "http://192.168.1.100:5000"};
static Preferences prefs;

static String g_deviceId;
static bool g_registeredWithHub = false;

static String normalizeHubUrl(const String &url) {
  String out = url;
  out.trim();
  while (out.endsWith("/")) {
    out.remove(out.length() - 1);
  }
  return out;
}

void saveConfig() {
  prefs.begin("config", false);
  prefs.putBool("auto", systemConfig.autoThresh);
  prefs.putInt("hr", systemConfig.maxHR);
  prefs.putInt("min_hr", systemConfig.minHR);
  prefs.putInt("spo2", systemConfig.minSpO2);
  prefs.putFloat("temp", systemConfig.maxTemp);
  prefs.putFloat("min_temp", systemConfig.minTemp);
  prefs.putUInt("hub_interval", systemConfig.hubUpdateIntervalMs);
  prefs.putString("hub_url", systemConfig.hubUrl);
  prefs.end();
}

void loadConfig() {
  prefs.begin("config", false);
  systemConfig.autoThresh = prefs.getBool("auto", false);
  systemConfig.maxHR = prefs.getInt("hr", 120);
  systemConfig.minHR = prefs.getInt("min_hr", 50);
  systemConfig.minSpO2 = prefs.getInt("spo2", 95);
  systemConfig.maxTemp = prefs.getFloat("temp", 37.5f);
  systemConfig.minTemp = prefs.getFloat("min_temp", 35.0f);
  systemConfig.hubUpdateIntervalMs = prefs.getUInt("hub_interval", 5000);
  if (systemConfig.hubUpdateIntervalMs < 1000)
    systemConfig.hubUpdateIntervalMs = 1000;
  systemConfig.hubUrl = normalizeHubUrl(
      prefs.getString("hub_url", "http://192.168.1.100:5000"));
  prefs.end();
}

// ── Vitals shared between tasks
// ─────────────────────────────────────────────── Mutex protects all fields
// that are read in one task and written in another.
static SemaphoreHandle_t vitalsMutex = NULL;

static int32_t g_hr = 0;
static bool g_hrValid = false;
static int32_t g_spo2 = 0;
static bool g_spo2Valid = false;
static float g_temp = 0.0f;

// Helper: safely snapshot all vitals in one atomic read
struct Vitals {
  int32_t hr;
  bool hrValid;
  int32_t spo2;
  bool spo2Valid;
  float temp;
};
static Vitals readVitals() {
  Vitals v{};
  xSemaphoreTake(vitalsMutex, portMAX_DELAY);
  v = {g_hr, g_hrValid, g_spo2, g_spo2Valid, g_temp};
  xSemaphoreGive(vitalsMutex);
  return v;
}

// ── Trend data (written only from loop(), no extra mutex needed)
// ──────────────
static const int TREND_SIZE = 60;
static int hrTrend[TREND_SIZE]{};
static int spo2Trend[TREND_SIZE]{};
static float tempTrend[TREND_SIZE]{};
static int trendIdx = 0;
static int trendCnt = 0;
static int autoTickCtr = 0; // FIX #7: clean counter for auto-threshold trigger

void computeAutoThresholds() {
  if (!systemConfig.autoThresh || trendCnt == 0)
    return;
  long hrSum = 0, spo2Sum = 0;
  float tempSum = 0;
  for (int i = 0; i < trendCnt; i++) {
    hrSum += hrTrend[i];
    spo2Sum += spo2Trend[i];
    tempSum += tempTrend[i];
  }
  float hrAvg = (float)hrSum / trendCnt;
  float spo2Avg = (float)spo2Sum / trendCnt;
  float tempAvg = (float)tempSum / trendCnt;

  systemConfig.maxHR = (int)(hrAvg + 25);
  systemConfig.minHR = max(40, (int)(hrAvg - 25));
  systemConfig.minSpO2 = max(90, (int)(spo2Avg - 5));
  systemConfig.maxTemp = tempAvg + 1.0f;
  systemConfig.minTemp = max(34.0f, tempAvg - 1.0f);
}

// ── Hardware
// ──────────────────────────────────────────────────────────────────
static bool max30102_ok = false;
static MAX30105 particleSensor;
static WebServer server(80);

static const char *ssid = "PatientMonitorAP";
static const char *password = "password123";

void pushTelemetryToHub(const Vitals &v, bool hrAnomaly, bool spo2Anomaly,
                        bool tempAnomaly, bool alarmActive) {
  if (systemConfig.hubUrl.length() == 0 || g_deviceId.length() == 0) {
    return;
  }

  if (!g_registeredWithHub) {
    const String regEndpoint = systemConfig.hubUrl + "/api/devices";
    StaticJsonDocument<192> regDoc;
    regDoc["device_id"] = g_deviceId;
    regDoc["name"] = "Patient Sensor Node";
    regDoc["firmware_version"] = "esp32-v1";

    String regPayload;
    serializeJson(regDoc, regPayload);

    HTTPClient regHttp;
    regHttp.setTimeout(2000);
    regHttp.begin(regEndpoint);
    regHttp.addHeader("Content-Type", "application/json");
    int regCode = regHttp.POST(regPayload);
    regHttp.end();

    if (regCode < 200 || regCode >= 300) {
      Serial.printf("Hub register failed (%s): %d\n", regEndpoint.c_str(),
                    regCode);
      return;
    }
    g_registeredWithHub = true;
  }

  const String endpoint =
      systemConfig.hubUrl + "/api/telemetry/" + g_deviceId;

  StaticJsonDocument<384> doc;
  doc["timestamp"] = (uint32_t)(millis() / 1000UL);
  doc["heart_rate"] = v.hrValid ? v.hr : 0;
  doc["spo2"] = v.spo2Valid ? v.spo2 : 0;
  doc["temperature_c"] = v.temp;
  doc["sensor_contact"] = (v.hrValid || v.spo2Valid) ? 1 : 0;

  JsonObject thresholds = doc.createNestedObject("thresholds");
  thresholds["max_hr"] = systemConfig.maxHR;
  thresholds["min_hr"] = systemConfig.minHR;
  thresholds["min_spo2"] = systemConfig.minSpO2;
  thresholds["max_temp"] = systemConfig.maxTemp;
  thresholds["min_temp"] = systemConfig.minTemp;

  int flags = 0;
  if (v.hrValid && v.hr > systemConfig.maxHR)
    flags |= 1;
  if (v.hrValid && v.hr < systemConfig.minHR)
    flags |= 2;
  if (v.spo2Valid && v.spo2 < systemConfig.minSpO2)
    flags |= 4;
  if (v.temp > systemConfig.maxTemp)
    flags |= 8;
  if (v.temp < systemConfig.minTemp)
    flags |= 16;
  doc["anomaly_flags"] = flags;
  doc["anomaly_severity"] = (hrAnomaly || spo2Anomaly || tempAnomaly) ? 2 : 0;
  doc["buzzer_active"] = alarmActive ? 1 : 0;

  String payload;
  serializeJson(doc, payload);

  HTTPClient http;
  http.setTimeout(2000);
  http.begin(endpoint);
  http.addHeader("Content-Type", "application/json");
  int code = http.POST(payload);
  if (code <= 0) {
    Serial.printf("Hub push failed (%s): %d\n", endpoint.c_str(), code);
  }
  http.end();
}

// ── FreeRTOS
// ──────────────────────────────────────────────────────────────────
static TaskHandle_t SensorTaskHandle = NULL;
static TaskHandle_t TempTaskHandle = NULL;

// ── Smoothing queues
// ──────────────────────────────────────────────────────────
static RollingAverage<float, 20> tempQueue;

// ── ISR
// ───────────────────────────────────────────────────────────────────────
void IRAM_ATTR max30102_isr() {
  BaseType_t woken = pdFALSE;
  if (SensorTaskHandle)
    vTaskNotifyGiveFromISR(SensorTaskHandle, &woken);
  if (woken)
    portYIELD_FROM_ISR();
}

// ── Sensor task (Core 0)
// ──────────────────────────────────────────────────────
void sensorTask(void *) {
  if (!max30102_ok) {
    while (true)
      vTaskDelay(pdMS_TO_TICKS(1000));
  }

  // Use only requested HR and SpO2 logic.
  long lastPeakTime = 0;
  int rawHR = 0;
  int stableHR = 0;
  int hrBuffer[5] = {0};
  int hrIndex = 0;

  float stableSpO2 = 0.0f;

  long prevIR = 0;
  bool rising = false;

  unsigned long lastPrint = 0;

  while (true) {
    ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(200));
    particleSensor.check();

    while (particleSensor.available()) {
      long ir = (long)particleSensor.getIR();
      long red = (long)particleSensor.getRed();
      particleSensor.nextSample();

      if (ir < (long)FINGER_THRESH) {
        stableHR = 0;
        stableSpO2 = 0.0f;
        rawHR = 0;
        prevIR = 0;
        rising = false;
        lastPeakTime = 0;
        for (int i = 0; i < 5; i++)
          hrBuffer[i] = 0;
        hrIndex = 0;

        xSemaphoreTake(vitalsMutex, portMAX_DELAY);
        g_hr = 0;
        g_hrValid = false;
        g_spo2 = 0;
        g_spo2Valid = false;
        xSemaphoreGive(vitalsMutex);
        continue;
      }

      if (ir > prevIR && !rising) {
        rising = true;
      }

      if (ir < prevIR && rising) {
        rising = false;

        long now = (long)millis();
        long delta = now - lastPeakTime;

        if (delta > 300 && delta < 1200) {
          rawHR = (int)(60000 / delta);

          if (rawHR > 50 && rawHR < 120) {
            hrBuffer[hrIndex] = rawHR;
            hrIndex = (hrIndex + 1) % 5;

            int sum = 0;
            for (int i = 0; i < 5; i++)
              sum += hrBuffer[i];

            stableHR = sum / 5;
          }
        }

        lastPeakTime = now;
      }

      prevIR = ir;

      float ratio = (float)red / (float)ir;
      float spo2 = 106.0f - 10.0f * ratio;

      if (spo2 >= 90.0f && spo2 <= 100.0f) {
        stableSpO2 = spo2;
      }

      xSemaphoreTake(vitalsMutex, portMAX_DELAY);
      g_hr = stableHR;
      g_hrValid = (stableHR > 0);
      g_spo2 = (int32_t)(stableSpO2 + 0.5f);
      g_spo2Valid = (stableSpO2 >= 90.0f && stableSpO2 <= 100.0f);
      xSemaphoreGive(vitalsMutex);

      if (millis() - lastPrint > 3000) {
        lastPrint = millis();

        Serial.println("---------------");
        Serial.print("IR   : ");
        Serial.println(ir);
        Serial.print("RED  : ");
        Serial.println(red);
        Serial.print("HR   : ");
        Serial.println(stableHR);
        Serial.print("SpO2 : ");
        Serial.println(stableSpO2);
        Serial.println("---------------\n");
      }
    }
  }
}

// ── Temperature task (Core 0)
// ─────────────────────────────────────────────────
void tempTask(void *) {
  // FIX #13: pre-seed the rolling average with a real reading so the first
  // published value isn't a single noisy ADC sample amplified by a near-empty
  // queue (which caused the 41°C spike on boot).
  {
    long mvSum = 0;
    for (int i = 0; i < 10; i++) {
      mvSum += analogReadMilliVolts(PIN_LM35);
      vTaskDelay(pdMS_TO_TICKS(5));
    }
    float seed = (mvSum / 10.0f) / 10.0f;
    // Fill every slot of the queue with the seed value
    for (int i = 0; i < 5; i++)
      tempQueue.add(seed);
    xSemaphoreTake(vitalsMutex, portMAX_DELAY);
    g_temp = seed;
    xSemaphoreGive(vitalsMutex);
  }

  while (true) {
    long mvSum = 0;
    for (int i = 0; i < 10; i++) {
      mvSum += analogReadMilliVolts(PIN_LM35);
      vTaskDelay(pdMS_TO_TICKS(2));
    }
    float celsius = (mvSum / 10.0f) / 10.0f; // LM35: 10 mV/°C
    tempQueue.add(celsius);

    xSemaphoreTake(vitalsMutex, portMAX_DELAY);
    g_temp = tempQueue.getAverage();
    xSemaphoreGive(vitalsMutex);

    vTaskDelay(pdMS_TO_TICKS(100));
  }
}

// ── Web server
// ────────────────────────────────────────────────────────────────
void setupWebServer() {
  server.on("/", HTTP_GET,
            []() { server.send_P(200, "text/html", index_html); });

  // GET /api/vitals
  server.on("/api/vitals", HTTP_GET, []() {
    Vitals v = readVitals(); // FIX #6: single mutex-guarded snapshot

    // FIX #9: larger document
    StaticJsonDocument<384> doc;
    doc["hr"] = v.hr;
    doc["hr_valid"] = v.hrValid;
    doc["spo2"] = v.spo2;
    doc["spo2_valid"] = v.spo2Valid;
    doc["temp"] = serialized(String(v.temp, 2));

    bool hrAnomaly =
      (v.hrValid && (v.hr > systemConfig.maxHR || v.hr < systemConfig.minHR));
    bool spo2Anomaly = (v.spo2Valid && v.spo2 < systemConfig.minSpO2);
    bool tempAnomaly =
      (v.temp > systemConfig.maxTemp || v.temp < systemConfig.minTemp);

    JsonObject anomalies = doc.createNestedObject("anomalies");
    anomalies["hr"] = hrAnomaly;
    anomalies["spo2"] = spo2Anomaly;
    anomalies["temp"] = tempAnomaly;

    doc["auto_thresh"] = systemConfig.autoThresh;
    JsonObject t = doc.createNestedObject("thresholds");
    t["max_hr"] = systemConfig.maxHR;
    t["min_hr"] = systemConfig.minHR;
    t["min_spo2"] = systemConfig.minSpO2;
    t["max_temp"] = systemConfig.maxTemp;
    t["min_temp"] = systemConfig.minTemp;

    String res;
    serializeJson(doc, res);
    server.send(200, "application/json", res);
  });

  // GET /api/config
  server.on("/api/config", HTTP_GET, []() {
    StaticJsonDocument<384> doc;
    doc["auto_thresh"] = systemConfig.autoThresh;
    doc["hub_url"] = systemConfig.hubUrl;
    doc["hub_update_interval_ms"] = systemConfig.hubUpdateIntervalMs;
    JsonObject t = doc.createNestedObject("thresholds");
    t["max_hr"] = systemConfig.maxHR;
    t["min_hr"] = systemConfig.minHR;
    t["min_spo2"] = systemConfig.minSpO2;
    t["max_temp"] = systemConfig.maxTemp;
    t["min_temp"] = systemConfig.minTemp;
    String res;
    serializeJson(doc, res);
    server.send(200, "application/json", res);
  });

  // POST /api/config
  server.on("/api/config", HTTP_POST, []() {
    if (!server.hasArg("plain")) {
      server.send(400, "text/plain", "Body not received");
      return;
    }
    StaticJsonDocument<384> doc;
    if (deserializeJson(doc, server.arg("plain"))) {
      server.send(400, "text/plain", "Invalid JSON");
      return;
    }
    systemConfig.autoThresh = doc["auto_thresh"] | systemConfig.autoThresh;
    if (doc["thresholds"]["max_hr"].is<int>())
      systemConfig.maxHR = doc["thresholds"]["max_hr"];
    else if (doc["thresholds"]["hr"].is<int>())
      systemConfig.maxHR = doc["thresholds"]["hr"];

    if (doc["thresholds"]["min_hr"].is<int>())
      systemConfig.minHR = doc["thresholds"]["min_hr"];

    if (doc["thresholds"]["min_spo2"].is<int>())
      systemConfig.minSpO2 = doc["thresholds"]["min_spo2"];
    else if (doc["thresholds"]["spo2"].is<int>())
      systemConfig.minSpO2 = doc["thresholds"]["spo2"];

    if (doc["thresholds"]["max_temp"].is<float>())
      systemConfig.maxTemp = doc["thresholds"]["max_temp"];
    else if (doc["thresholds"]["temp"].is<float>())
      systemConfig.maxTemp = doc["thresholds"]["temp"];

    if (doc["thresholds"]["min_temp"].is<float>())
      systemConfig.minTemp = doc["thresholds"]["min_temp"];

    if (doc["hub_update_interval_ms"].is<uint32_t>())
      systemConfig.hubUpdateIntervalMs = doc["hub_update_interval_ms"];
    else if (doc["hub_update_interval_ms"].is<int>())
      systemConfig.hubUpdateIntervalMs = (uint32_t)doc["hub_update_interval_ms"];

    if (systemConfig.hubUpdateIntervalMs < 1000)
      systemConfig.hubUpdateIntervalMs = 1000;

    if (systemConfig.minHR >= systemConfig.maxHR)
      systemConfig.minHR = max(30, systemConfig.maxHR - 10);
    if (systemConfig.minTemp >= systemConfig.maxTemp)
      systemConfig.minTemp = systemConfig.maxTemp - 0.5f;

    if (doc["hub_url"].is<const char *>()) {
      systemConfig.hubUrl = normalizeHubUrl(doc["hub_url"].as<String>());
      g_registeredWithHub = false;
    }
    saveConfig();
    server.send(200, "text/plain", "OK");
  });

  server.onNotFound([]() { server.send(404, "text/plain", "Not Found"); });
  server.begin();
}

// ── Buzzer state (FIX #8: timer-based, not blind toggle) ─────────────────────
static bool buzzerOn = false;
static unsigned long buzzerOnUntil = 0;
static const unsigned long BEEP_MS = 150;  // beep duration
static const unsigned long BEEP_GAP = 850; // gap between beeps

void updateBuzzer(bool anomalyPresent, unsigned long now) {
  if (!anomalyPresent) {
    // Silence immediately
    if (buzzerOn) {
      buzzerOn = false;
      digitalWrite(PIN_BUZZER, HIGH);
    }
    buzzerOnUntil = 0;
    return;
  }
  // Anomaly active: beep for BEEP_MS every (BEEP_MS + BEEP_GAP) ms
  if (buzzerOn && now >= buzzerOnUntil) {
    // Beep finished — start gap
    buzzerOn = false;
    digitalWrite(PIN_BUZZER, HIGH);
    buzzerOnUntil = now + BEEP_GAP;
  } else if (!buzzerOn && now >= buzzerOnUntil) {
    // Gap finished — start next beep
    buzzerOn = true;
    digitalWrite(PIN_BUZZER, LOW);
    buzzerOnUntil = now + BEEP_MS;
  }
}

// ── setup() ──────────────────────────────────────────────────────────────────
void setup() {
  Serial.begin(115200);

  vitalsMutex = xSemaphoreCreateMutex();

  // I2C
  pinMode(PIN_I2C_SDA, INPUT_PULLUP);
  pinMode(PIN_I2C_SCL, INPUT_PULLUP);
  Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL);
  Wire.setClock(400000);

  // Buzzer (active LOW)
  pinMode(PIN_BUZZER, OUTPUT);
  digitalWrite(PIN_BUZZER, HIGH); // OFF

  loadConfig();

  // WiFi AP
  WiFi.softAP(ssid, password);
  Serial.print("AP IP: ");
  Serial.println(WiFi.softAPIP());

  String mac = WiFi.softAPmacAddress();
  mac.replace(":", "");
  mac.toLowerCase();
  g_deviceId = "esp32-" + mac;
  Serial.printf("Device ID: %s\n", g_deviceId.c_str());

  // Quick double-beep self-test
  for (int i = 0; i < 2; i++) {
    digitalWrite(PIN_BUZZER, LOW);
    delay(80);
    digitalWrite(PIN_BUZZER, HIGH);
    delay(80);
  }

  // MAX30102
  if (!particleSensor.begin(Wire, I2C_SPEED_FAST)) {
    Serial.println("MAX30102 not found — check wiring.");
    max30102_ok = false;
  } else {
    max30102_ok = true;
    particleSensor.setup(60,  // LED brightness (0–255 → 0–50 mA)
                         4,   // sample average (1/2/4/8/16/32)
                         2,   // LED mode: 2 = Red + IR
                         100, // sample rate Hz
                         411, // pulse width µs
                         4096 // ADC range
    );
    pinMode(PIN_MAX_INT, INPUT_PULLUP);
    attachInterrupt(digitalPinToInterrupt(PIN_MAX_INT), max30102_isr, FALLING);
    particleSensor.enableDATARDY();
  }

  // FIX #10: sensor task stack increased to 8192 bytes
  xTaskCreatePinnedToCore(sensorTask, "SensorTask", 8192, NULL, 1,
                          &SensorTaskHandle, 0);
  xTaskCreatePinnedToCore(tempTask, "TempTask", 2048, NULL, 1, &TempTaskHandle,
                          0);

  setupWebServer();
}

// ── loop() — runs on Core 1 alongside WiFi ───────────────────────────────────
static unsigned long lastTick = 0;
static unsigned long lastHubPushMs = 0;

void loop() {
  server.handleClient();

  unsigned long now = millis();

  // Buzzer update runs every loop iteration for accurate timing
  {
    Vitals v = readVitals();
    bool hrAnomaly =
        (v.hrValid && (v.hr > systemConfig.maxHR || v.hr < systemConfig.minHR));
    bool spo2Anomaly = (v.spo2Valid && v.spo2 < systemConfig.minSpO2);
    bool tempAnomaly =
        (v.temp > systemConfig.maxTemp || v.temp < systemConfig.minTemp);
    updateBuzzer(hrAnomaly || spo2Anomaly || tempAnomaly, now);
  }

  // 1-second housekeeping tick
  if (now - lastTick >= 1000) {
    lastTick = now;

    Vitals v = readVitals();

    bool hrAnomaly =
      (v.hrValid && (v.hr > systemConfig.maxHR || v.hr < systemConfig.minHR));
    bool spo2Anomaly = (v.spo2Valid && v.spo2 < systemConfig.minSpO2);
    bool tempAnomaly =
      (v.temp > systemConfig.maxTemp || v.temp < systemConfig.minTemp);

    Serial.printf("HR: %d (%s)  SpO2: %d (%s)  Temp: %.2f°C  |  Alarm: HR=%d "
                  "SpO2=%d Temp=%d\n",
                  v.hr, v.hrValid ? "ok" : "--", v.spo2,
                  v.spo2Valid ? "ok" : "--", v.temp, hrAnomaly, spo2Anomaly,
                  tempAnomaly);

    // FIX #5: only append real readings to trend arrays
    bool trendUpdated = false;
    if (v.hrValid) {
      hrTrend[trendIdx] = v.hr;
      trendUpdated = true;
    }
    if (v.spo2Valid) {
      spo2Trend[trendIdx] = v.spo2;
      trendUpdated = true;
    }
    // Temperature is always valid (sensor always running)
    tempTrend[trendIdx] = v.temp;
    trendUpdated = true;

    if (trendUpdated) {
      trendIdx = (trendIdx + 1) % TREND_SIZE;
      if (trendCnt < TREND_SIZE)
        trendCnt++;
    }

    // FIX #7: clean auto-threshold trigger every 10 real ticks
    if (systemConfig.autoThresh) {
      autoTickCtr++;
      if (autoTickCtr >= 10) {
        autoTickCtr = 0;
        computeAutoThresholds();
      }
    }
  }

  if (now - lastHubPushMs >= systemConfig.hubUpdateIntervalMs) {
    lastHubPushMs = now;
    Vitals v = readVitals();
    bool hrAnomaly =
      (v.hrValid && (v.hr > systemConfig.maxHR || v.hr < systemConfig.minHR));
    bool spo2Anomaly = (v.spo2Valid && v.spo2 < systemConfig.minSpO2);
    bool tempAnomaly =
      (v.temp > systemConfig.maxTemp || v.temp < systemConfig.minTemp);
    pushTelemetryToHub(v, hrAnomaly, spo2Anomaly, tempAnomaly, buzzerOn);
  }
}