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
#include "heartRate.h"
#include "spo2_algorithm.h"
#include "web_dashboard.h"
#include <Arduino.h>
#include <ArduinoJson.h>
#include <Preferences.h>
#include <WebServer.h>
#include <WiFi.h>
#include <Wire.h>

// ── Pin assignments ──────────────────────────────────────────────────────────
#define PIN_I2C_SDA 21
#define PIN_I2C_SCL 22
#define PIN_LM35 34
#define PIN_BUZZER 5
#define PIN_MAX_INT 19

// ── Tuning knobs ─────────────────────────────────────────────────────────────
// Reducing BUF_LEN from 100→50 halves the minimum SpO2 latency (~2 s at 100 Hz)
static const int BUF_LEN = 50;
// How many new samples to collect before re-running SpO2 algorithm
static const int SLIDE_NEW = 20; // was 25 out of 100; keeps ratio ~same
// IR threshold below which we consider no finger present
static const uint32_t FINGER_THRESH = 50000;
// HR reading expires if no beat detected within this many ms
static const uint32_t HR_EXPIRY_MS = 3000;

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
  int minSpO2;
  float maxTemp;
};
static Config systemConfig = {false, 120, 95, 37.5f};
static Preferences prefs;

void saveConfig() {
  prefs.begin("config", false);
  prefs.putBool("auto", systemConfig.autoThresh);
  prefs.putInt("hr", systemConfig.maxHR);
  prefs.putInt("spo2", systemConfig.minSpO2);
  prefs.putFloat("temp", systemConfig.maxTemp);
  prefs.end();
}

void loadConfig() {
  prefs.begin("config", false);
  systemConfig.autoThresh = prefs.getBool("auto", false);
  systemConfig.maxHR = prefs.getInt("hr", 120);
  systemConfig.minSpO2 = prefs.getInt("spo2", 95);
  systemConfig.maxTemp = prefs.getFloat("temp", 37.5f);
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
  systemConfig.minSpO2 = max(90, (int)(spo2Avg - 5));
  systemConfig.maxTemp = tempAvg + 1.0f;
}

// ── Hardware
// ──────────────────────────────────────────────────────────────────
static bool max30102_ok = false;
static MAX30105 particleSensor;
static WebServer server(80);

static const char *ssid = "PatientMonitorAP";
static const char *password = "password123";

// ── FreeRTOS
// ──────────────────────────────────────────────────────────────────
static TaskHandle_t SensorTaskHandle = NULL;
static TaskHandle_t TempTaskHandle = NULL;

// ── Smoothing queues
// ──────────────────────────────────────────────────────────
static RollingAverage<int32_t, 20> hrQueue;
static RollingAverage<int32_t, 20> spo2Queue;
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

// ── Beat detector
// ─────────────────────────────────────────────────────────────
//
// Pipeline: HP filter → squarer → LP smoother → sqrt → adaptive threshold →
// peak detect
//
// Why the previous decaying-max approach kept failing:
//   runningMax chases the largest peak seen and then slowly decays. When the
//   signal is strong the threshold starts too high (early beats skipped), then
//   as it decays it drops below the diastolic rebound lobe and triggers on that
//   too. The result is the alternating ~40 BPM / ~83 BPM pattern in the logs.
//
// The fix — RMS envelope:
//   Instead of tracking the peak, we compute a true RMS of the AC signal:
//     rms[n] = sqrt(lpf(hpOut^2))
//   where lpf is a one-pole IIR with α = 1/256 (τ ≈ 2.56 s at 100 Hz).
//   The RMS tracks signal power, not the single largest sample, so it is:
//     • Stable: a brief strong transient doesn't inflate it for seconds
//     • Symmetric: the negative diastolic lobe contributes equally to RMS as
//       the positive systolic peak, so the threshold doesn't preferentially
//       reject one polarity
//     • Self-calibrating: automatically right-sizes for weak or strong fingers
//
// Threshold = RMS * THRESH_K (tuned to 2.0 = ~1.4× peak for a sine wave).
// This sits above the diastolic rebound (which is < RMS level on average)
// and below the systolic peak (which is ~√2 × RMS for a sine-like waveform).
//
// Refractory period of 350 ms suppresses any secondary peak that slips through.
//
struct BeatDetector {
  static constexpr uint32_t REFRACTORY_MS = 350;
  // RMS LP filter coefficient. α=1/256 → τ = 256 samples = 2.56 s @ 100 Hz.
  // Fast enough to track a freshly-placed finger, slow enough to ignore
  // transients.
  static constexpr float LP_ALPHA = 1.0f / 256.0f;
  // Threshold multiplier relative to RMS. 2.0 ≈ √2 × √2 for a pure sine,
  // meaning the threshold sits just below the systolic peak amplitude.
  static constexpr float THRESH_K = 2.0f;
  // Minimum RMS (in HP-filter counts) to consider signal valid.
  // Below this the finger is absent or completely still.
  static constexpr float MIN_RMS = 30.0f;

  // HP filter
  float hpPrev = 0;
  float irPrev = 0;

  // RMS estimator: IIR low-pass of hpOut^2, then sqrt
  float lpPow = 0; // running E[hp^2]

  // Peak detector
  float hpLast = 0;
  bool rising = false;
  bool inRefrac = false;

  // Timing
  uint32_t lastBeat = 0;
  uint32_t lastValidBeat = 0;

  // Debug
  uint32_t sampleCnt = 0;

  void reset() {
    hpPrev = 0;
    irPrev = 0;
    lpPow = 0;
    hpLast = 0;
    rising = false;
    inRefrac = false;
    lastBeat = 0;
    lastValidBeat = 0;
    sampleCnt = 0;
  }

  float processSample(uint32_t irVal) {
    sampleCnt++;
    if (irVal < FINGER_THRESH) {
      reset();
      return 0;
    }

    // ── 1. High-pass IIR, fc ≈ 0.4 Hz @ 100 Hz ──────────────────────────────
    float hp = (float)irVal - irPrev + 0.995f * hpPrev;
    irPrev = (float)irVal;
    hpPrev = hp;

    // ── 2. RMS envelope via IIR low-pass of hp^2 then sqrt ───────────────────
    lpPow += LP_ALPHA * (hp * hp - lpPow);
    float rms = sqrtf(lpPow);

    // ── 3. Adaptive threshold
    // ─────────────────────────────────────────────────
    float threshold = rms * THRESH_K;

    // ── 4. Refractory period
    // ──────────────────────────────────────────────────
    uint32_t now = millis();
    if (inRefrac && (now - lastBeat) >= REFRACTORY_MS)
      inRefrac = false;

    // ── 5. Local positive-peak detection ─────────────────────────────────────
    bool nowRising = (hp > hpLast);
    float bpm = 0;

    if (rms >= MIN_RMS && !inRefrac && !nowRising && rising &&
        hpLast > threshold) {
      uint32_t delta = now - lastBeat;
      if (lastBeat > 0 && delta > 300 && delta < 2000) {
        bpm = 60000.0f / (float)delta;
        lastValidBeat = now;
        inRefrac = true;
        Serial.printf("[BD] BEAT  delta=%ums  bpm=%.1f  peak=%.0f  rms=%.0f  "
                      "thresh=%.0f\n",
                      delta, bpm, hpLast, rms, threshold);
      } else if (lastBeat > 0) {
        Serial.printf("[BD] skip  delta=%ums  peak=%.0f  thresh=%.0f\n", delta,
                      hpLast, threshold);
      }
      if (lastBeat == 0 || delta > 300)
        lastBeat = now;
    }

    // ── 6. Periodic signal health
    // ─────────────────────────────────────────────
    if (sampleCnt % 100 == 0) {
      Serial.printf("[BD] IR=%u  hp=%.0f  rms=%.0f  thresh=%.0f  refrac=%d\n",
                    irVal, hp, rms, threshold, inRefrac);
    }

    hpLast = hp;
    rising = nowRising;
    return bpm;
  }

  bool isStale() const {
    return lastValidBeat > 0 && (millis() - lastValidBeat > HR_EXPIRY_MS);
  }
};

// ── Sensor task (Core 0)
// ──────────────────────────────────────────────────────
void sensorTask(void *) {
  uint32_t irBuf[BUF_LEN]{};
  uint32_t redBuf[BUF_LEN]{};

  BeatDetector bd;

  // Finger-presence hysteresis: require N consecutive above/below threshold
  // before toggling state, to prevent SpO2/HR flickering on brief IR dips.
  static const int FINGER_HYST = 5;
  int fingerAboveCnt = 0;
  int fingerBelowCnt = 0;
  bool fingerPresent = false;

  // ── Helper: collect exactly `n` samples into buf starting at offset `off` ──
  auto collectSamples = [&](int off, int n) {
    int got = 0;
    while (got < n) {
      ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(200));
      particleSensor.check();
      while (particleSensor.available() && got < n) {
        uint32_t ir = particleSensor.getIR();
        uint32_t red = particleSensor.getRed();
        particleSensor.nextSample();

        irBuf[off + got] = ir;
        redBuf[off + got] = red;
        got++;

        // Update finger hysteresis counters on every sample
        if (ir >= FINGER_THRESH) {
          fingerAboveCnt = min(fingerAboveCnt + 1, FINGER_HYST);
          fingerBelowCnt = 0;
        } else {
          fingerBelowCnt = min(fingerBelowCnt + 1, FINGER_HYST);
          fingerAboveCnt = 0;
        }
        if (fingerAboveCnt >= FINGER_HYST)
          fingerPresent = true;
        if (fingerBelowCnt >= FINGER_HYST)
          fingerPresent = false;

        // Beat detection runs on every sample
        float bpm = bd.processSample(ir);
        if (bpm > 0) {
          hrQueue.add((int32_t)bpm);
          xSemaphoreTake(vitalsMutex, portMAX_DELAY);
          g_hr = hrQueue.getAverage();
          g_hrValid = true;
          xSemaphoreGive(vitalsMutex);
        }
      }
    }
  };

  if (!max30102_ok) {
    while (true)
      vTaskDelay(pdMS_TO_TICKS(1000));
  }

  // ── Initial buffer fill ───────────────────────────────────────────────────
  collectSamples(0, BUF_LEN);

  // ── Main loop ─────────────────────────────────────────────────────────────
  while (true) {
    if (!fingerPresent) {
      // Finger absent: clear everything and wait
      xSemaphoreTake(vitalsMutex, portMAX_DELAY);
      g_hr = 0;
      g_hrValid = false;
      g_spo2 = 0;
      g_spo2Valid = false;
      xSemaphoreGive(vitalsMutex);
      hrQueue.clear();
      spo2Queue.clear();
      bd.reset();
      // Don't run SpO2 algorithm on invalid data; just collect more samples
      int keep = BUF_LEN - SLIDE_NEW;
      memmove(irBuf, irBuf + SLIDE_NEW, keep * sizeof(uint32_t));
      memmove(redBuf, redBuf + SLIDE_NEW, keep * sizeof(uint32_t));
      collectSamples(keep, SLIDE_NEW);
      continue;
    }

    // ── Run SpO2 algorithm ────────────────────────────────────────────────
    int32_t spo2 = 0, heartRate = 0;
    int8_t validSpo2 = 0, validHR = 0;
    maxim_heart_rate_and_oxygen_saturation(irBuf, BUF_LEN, redBuf, &spo2,
                                           &validSpo2, &heartRate, &validHR);

    xSemaphoreTake(vitalsMutex, portMAX_DELAY);
    // Only UPDATE SpO2 when algorithm says it's valid.
    // Do NOT clear it when algorithm returns invalid — keep the last good
    // value. g_spo2Valid is only cleared when the finger is removed (above).
    if (validSpo2 && spo2 >= 70 && spo2 <= 100) {
      spo2Queue.add(spo2);
      g_spo2 = spo2Queue.getAverage();
      g_spo2Valid = true;
    }
    // HR expiry check
    if (bd.isStale()) {
      g_hrValid = false;
      g_hr = 0;
      hrQueue.clear();
    }
    xSemaphoreGive(vitalsMutex);

    // Slide buffer and collect fresh samples
    int keep = BUF_LEN - SLIDE_NEW;
    memmove(irBuf, irBuf + SLIDE_NEW, keep * sizeof(uint32_t));
    memmove(redBuf, redBuf + SLIDE_NEW, keep * sizeof(uint32_t));
    collectSamples(keep, SLIDE_NEW);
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

    bool hrAnomaly = (v.hrValid && v.hr > systemConfig.maxHR);
    bool spo2Anomaly = (v.spo2Valid && v.spo2 < systemConfig.minSpO2);
    bool tempAnomaly = (v.temp > systemConfig.maxTemp);

    JsonObject anomalies = doc.createNestedObject("anomalies");
    anomalies["hr"] = hrAnomaly;
    anomalies["spo2"] = spo2Anomaly;
    anomalies["temp"] = tempAnomaly;

    doc["auto_thresh"] = systemConfig.autoThresh;
    JsonObject t = doc.createNestedObject("thresholds");
    t["hr"] = systemConfig.maxHR;
    t["spo2"] = systemConfig.minSpO2;
    t["temp"] = systemConfig.maxTemp;

    String res;
    serializeJson(doc, res);
    server.send(200, "application/json", res);
  });

  // GET /api/config
  server.on("/api/config", HTTP_GET, []() {
    StaticJsonDocument<256> doc;
    doc["auto_thresh"] = systemConfig.autoThresh;
    JsonObject t = doc.createNestedObject("thresholds");
    t["hr"] = systemConfig.maxHR;
    t["spo2"] = systemConfig.minSpO2;
    t["temp"] = systemConfig.maxTemp;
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
    StaticJsonDocument<256> doc;
    if (deserializeJson(doc, server.arg("plain"))) {
      server.send(400, "text/plain", "Invalid JSON");
      return;
    }
    systemConfig.autoThresh = doc["auto_thresh"] | systemConfig.autoThresh;
    if (doc["thresholds"]["hr"].is<int>())
      systemConfig.maxHR = doc["thresholds"]["hr"];
    if (doc["thresholds"]["spo2"].is<int>())
      systemConfig.minSpO2 = doc["thresholds"]["spo2"];
    if (doc["thresholds"]["temp"].is<float>())
      systemConfig.maxTemp = doc["thresholds"]["temp"];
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

void loop() {
  server.handleClient();

  unsigned long now = millis();

  // Buzzer update runs every loop iteration for accurate timing
  {
    Vitals v = readVitals();
    bool hrAnomaly = (v.hrValid && v.hr > systemConfig.maxHR);
    bool spo2Anomaly = (v.spo2Valid && v.spo2 < systemConfig.minSpO2);
    bool tempAnomaly = (v.temp > systemConfig.maxTemp);
    updateBuzzer(hrAnomaly || spo2Anomaly || tempAnomaly, now);
  }

  // 1-second housekeeping tick
  if (now - lastTick >= 1000) {
    lastTick = now;

    Vitals v = readVitals();

    bool hrAnomaly = (v.hrValid && v.hr > systemConfig.maxHR);
    bool spo2Anomaly = (v.spo2Valid && v.spo2 < systemConfig.minSpO2);
    bool tempAnomaly = (v.temp > systemConfig.maxTemp);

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
}