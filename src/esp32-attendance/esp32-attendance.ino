#include <WiFi.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <SPI.h>
#include <MFRC522.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <time.h>
#include "esp_sleep.h"
#include "esp_task_wdt.h"
#include <ArduinoOTA.h>

// Muat konfigurasi kredensial dari file config.h
#if __has_include("config.h")
  #include "config.h"
#else
  #include "config.h.example"
#endif

// ==========================================
// DEFINISI HARDWARE & PINOUT
// ==========================================
#define SS_PIN 5
#define RST_PIN 4
MFRC522 rfid(SS_PIN, RST_PIN);

#define BUZZER_PIN 15
#define BUZZER_FREQ 2000
#define BUZZER_DUR_MS 150

#define OLED_WIDTH 128
#define OLED_HEIGHT 64
#define OLED_RESET -1
#define OLED_ADDR 0x3C
Adafruit_SSD1306 display(OLED_WIDTH, OLED_HEIGHT, &Wire, OLED_RESET);

// ==========================================
// NTP & WAKTU
// ==========================================
const char* ntpServer = "pool.ntp.org";
const long gmtOffsetSec = 7 * 3600; // GMT+7 (WIB)
const int daylightOffsetSec = 0;

long g_windowEndSec = -1;
#define WDT_TIMEOUT_SEC 30
#define SCAN_DEBOUNCE_MS 2000

// ==========================================
// FREERTOS OBJECTS
// ==========================================
struct UidMsg {
  char uid[24];
};

QueueHandle_t uidQueue;
TaskHandle_t rfidTaskHandle;
TaskHandle_t attendanceTaskHandle;
SemaphoreHandle_t scanGate;

// ==========================================
// SOUND FUNCTIONS
// ==========================================
void beepTit() {
  tone(BUZZER_PIN, BUZZER_FREQ, BUZZER_DUR_MS);
}

void beepTitTit() {
  tone(BUZZER_PIN, BUZZER_FREQ, 100);
  vTaskDelay(pdMS_TO_TICKS(150));
  tone(BUZZER_PIN, BUZZER_FREQ, 100);
}

void beepTik() {
  tone(BUZZER_PIN, 3500, 40);
}

// ==========================================
// DISPLAY FUNCTIONS
// ==========================================
String getTimeString() {
  struct tm timeinfo;
  if (!getLocalTime(&timeinfo, 500)) {
    return "--:--:--";
  }
  char buf[9];
  strftime(buf, sizeof(buf), "%H:%M:%S", &timeinfo);
  return String(buf);
}

void drawCentered(const char* text, int y, uint8_t size) {
  int16_t x1, y1;
  uint16_t w, h;
  display.setTextSize(size);
  display.getTextBounds(text, 0, y, &x1, &y1, &w, &h);
  display.setCursor((OLED_WIDTH - (int)w) / 2, y);
  display.print(text);
}

void oledIdle() {
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);
  drawCentered("Sistem Absensi", 18, 1);
  drawCentered("Tempelkan Kartu", 36, 1);
  display.display();
}

void oledLoading() {
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);
  drawCentered("MEMPROSES", 14, 2);
  drawCentered("Mengirim data...", 40, 1);
  display.display();
}

void oledResult(const char* title, const char* subtitle, const char* info) {
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);
  drawCentered(title, 10, 2);
  drawCentered(subtitle, 34, 1);
  drawCentered(info, 48, 1);
  display.display();
}

void oledIgnored() {
  display.clearDisplay();
  display.setTextColor(SSD1306_WHITE);
  drawCentered("MOHON", 14, 2);
  drawCentered("TUNGGU", 38, 2);
  display.display();
}

// ==========================================
// TIME & POWER MANAGEMENT
// ==========================================
bool isTimeValid() {
  struct tm timeinfo;
  if (!getLocalTime(&timeinfo, 1000)) return false;
  return timeinfo.tm_year >= (2024 - 1900);
}

bool getActiveWindow(long nowSec, long& windowEndSec) {
  const long startSec = ACTIVE_START_HOUR * 3600L + ACTIVE_START_MIN * 60L;
  const long endSec = ACTIVE_END_HOUR * 3600L + ACTIVE_END_MIN * 60L;

  if (nowSec >= startSec && nowSec < endSec) {
    windowEndSec = endSec;
    return true;
  }
  return false;
}

long secondsUntilNextWindow(long nowSec) {
  const long startSec = ACTIVE_START_HOUR * 3600L + ACTIVE_START_MIN * 60L;
  const long ONE_DAY = 24L * 3600L;

  if (nowSec < startSec) return startSec - nowSec;
  return (ONE_DAY - nowSec) + startSec;
}

void enterDeepSleepFor(long sleepSeconds, const char* reason) {
  Serial.printf("%s -> Deep Sleep selama %ld detik.\n", reason, sleepSeconds);
  Serial.flush();

  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);

  esp_sleep_enable_timer_wakeup((uint64_t)sleepSeconds * 1000000ULL);
  esp_deep_sleep_start();
}

// ==========================================
// WIFI & OTA SETUP
// ==========================================
void ensureWiFiConnected() {
  if (WiFi.status() == WL_CONNECTED) return;

  Serial.println("WiFi terputus! Menyambungkan kembali...");
  WiFi.disconnect();
  WiFi.reconnect();

  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 8000) {
    esp_task_wdt_reset();
    vTaskDelay(pdMS_TO_TICKS(250));
  }

  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("WiFi berhasil terhubung kembali.");
  } else {
    Serial.println("Gagal menghubungkan kembali ke WiFi.");
  }
}

void connectWiFiAndSyncTime() {
  Serial.print("Menghubungkan ke WiFi...");
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  int attempt = 0;
  const int MAX_ATTEMPTS = 40;

  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
    esp_task_wdt_reset();

    attempt++;
    if (attempt >= MAX_ATTEMPTS) {
      Serial.println("\nGagal konek WiFi, restart ESP32...");
      Serial.flush();
      esp_restart();
    }
  }

  Serial.println("\nWiFi Terhubung! IP: " + WiFi.localIP().toString());
  WiFi.setSleep(false); // Nonaktifkan sleep mode WiFi agar OTA responsif

  configTime(gmtOffsetSec, daylightOffsetSec, ntpServer);

  for (int i = 0; i < 20; i++) {
    esp_task_wdt_reset();
    if (isTimeValid()) {
      Serial.println("Waktu valid berhasil disinkronkan via NTP.");
      return;
    }
    delay(500);
  }
  Serial.println("Peringatan: Gagal sinkronisasi waktu valid NTP!");
}

void setupOTA() {
  ArduinoOTA.setHostname(OTA_HOSTNAME);
  ArduinoOTA.setPassword(OTA_PASSWORD);

  ArduinoOTA.onStart([]() {
    String type = (ArduinoOTA.getCommand() == U_FLASH) ? "sketch" : "filesystem";
    Serial.println("Mulai Update OTA: " + type);

    // Hentikan task RFID dan Absensi agar resource penuh untuk OTA
    if (rfidTaskHandle != NULL) vTaskSuspend(rfidTaskHandle);
    if (attendanceTaskHandle != NULL) vTaskSuspend(attendanceTaskHandle);

    display.clearDisplay();
    display.setTextColor(SSD1306_WHITE);
    drawCentered("UPDATE OTA", 15, 2);
    drawCentered("0%", 40, 2);
    display.display();
  });

  ArduinoOTA.onEnd([]() {
    Serial.println("\nUpdate Selesai! Restarting...");
    display.clearDisplay();
    drawCentered("BERHASIL", 15, 2);
    drawCentered("Restarting...", 40, 1);
    display.display();
    beepTit();
  });

  static int lastProgressPercent = -1;
  ArduinoOTA.onProgress([](unsigned int progress, unsigned int total) {
    esp_task_wdt_reset();
    int persen = (progress / (total / 100));

    // Update layar OLED hanya per 5% agar tidak membebani buffer TCP
    if (persen - lastProgressPercent >= 5 || persen == 100) {
      lastProgressPercent = persen;
      Serial.printf("Progress: %u%%\n", persen);

      display.clearDisplay();
      drawCentered("UPDATING...", 12, 1);
      char buf[16];
      sprintf(buf, "%d%%", persen);
      drawCentered(buf, 32, 2);
      display.display();
    }
  });

  ArduinoOTA.onError([](ota_error_t error) {
    Serial.printf("Error OTA[%u]\n", error);
    oledIdle();
    if (rfidTaskHandle != NULL) vTaskResume(rfidTaskHandle);
    if (attendanceTaskHandle != NULL) vTaskResume(attendanceTaskHandle);
  });

  ArduinoOTA.begin();
  Serial.println("OTA Service aktif.");
}

// ==========================================
// FREERTOS TASKS
// ==========================================
void TaskRFID(void* pvParameters) {
  uint32_t lastScanMs = 0;

  for (;;) {
    esp_task_wdt_reset();

    if (rfid.PICC_IsNewCardPresent() && rfid.PICC_ReadCardSerial()) {
      uint32_t now = millis();

      if (now - lastScanMs >= SCAN_DEBOUNCE_MS) {
        lastScanMs = now;

        UidMsg msg;
        String uid = "";
        for (byte i = 0; i < rfid.uid.size; i++) {
          if (rfid.uid.uidByte[i] < 0x10) uid += "0";
          uid += String(rfid.uid.uidByte[i], HEX);
          if (i < rfid.uid.size - 1) uid += ":";
        }
        uid.toUpperCase();
        uid.toCharArray(msg.uid, sizeof(msg.uid));

        Serial.print("UID terbaca: ");
        Serial.println(msg.uid);

        if (xSemaphoreTake(scanGate, 0) == pdTRUE) {
          beepTik();

          if (xQueueSend(uidQueue, &msg, 0) != pdTRUE) {
            xSemaphoreGive(scanGate);
          }
        } else {
          Serial.println("Scan diabaikan: antrean/proses sebelumnya masih berjalan.");
          oledIgnored();
          tone(BUZZER_PIN, 1000, 100);
        }
      }

      rfid.PICC_HaltA();
      rfid.PCD_StopCrypto1();
    }

    vTaskDelay(pdMS_TO_TICKS(50));
  }
}

void TaskAttendance(void* pvParameters) {
  UidMsg msg;

  for (;;) {
    esp_task_wdt_reset();

    if (xQueueReceive(uidQueue, &msg, pdMS_TO_TICKS(2000)) == pdTRUE) {
      oledLoading();
      esp_task_wdt_reset();

      ensureWiFiConnected();

      int httpResponseCode = -1;
      String responseBody = "";

      if (WiFi.status() != WL_CONNECTED) {
        Serial.println("WiFi offline!");
      } else {
        WiFiClientSecure client;
        client.setInsecure();
        client.setTimeout(10000);

        HTTPClient http;
        http.setTimeout(10000);
        http.begin(client, SERVER_URL);
        http.addHeader("Content-Type", "application/json");
        http.addHeader("x-device-code", DEVICE_CODE);
        http.addHeader("x-device-secret", DEVICE_SECRET);
        http.addHeader("bypass-tunnel-reminder", "true");

        String jsonData = "{\"device_code\":\"" + String(DEVICE_CODE) + "\",\"card_uid\":\"" + String(msg.uid) + "\"}";
        Serial.println("Mengirim data: " + jsonData);

        esp_task_wdt_reset();
        httpResponseCode = http.POST(jsonData);
        esp_task_wdt_reset();

        Serial.printf("HTTP Code: %d\n", httpResponseCode);

        if (httpResponseCode > 0) {
          responseBody = http.getString();
          Serial.println("Respon Server: " + responseBody);
        } else {
          Serial.printf("HTTP Error: %s\n", http.errorToString(httpResponseCode).c_str());
        }

        http.end();
        client.stop();
      }

      esp_task_wdt_reset();
      String jam = getTimeString();

      if (httpResponseCode == 200 || httpResponseCode == 201) {
        bool isClockIn = (responseBody.indexOf("\"action\":\"clock_in\"") >= 0 || responseBody.indexOf("\"action\": \"clock_in\"") >= 0 || responseBody.indexOf("success: clock_in") >= 0);

        bool isClockOut = (responseBody.indexOf("\"action\":\"clock_out\"") >= 0 || responseBody.indexOf("\"action\": \"clock_out\"") >= 0 || responseBody.indexOf("\"action\":\"updated\"") >= 0 || responseBody.indexOf("\"action\": \"updated\"") >= 0 || responseBody.indexOf("success: clock_out") >= 0 || responseBody.indexOf("success: updated") >= 0);

        if (isClockIn) {
          oledResult("BERHASIL", "ABSEN MASUK", jam.c_str());
        } else if (isClockOut) {
          oledResult("BERHASIL", "ABSEN PULANG", jam.c_str());
        } else {
          oledResult("BERHASIL", "Absensi Tercatat", jam.c_str());
        }
        beepTit();
      } else if (httpResponseCode == 429) {
        oledResult("TUNGGU", "Terlalu Cepat", "Jeda tap 60 detik");
        beepTitTit();
      } else if (httpResponseCode == 404) {
        oledResult("GAGAL", "Kartu Tidak Ada", "Belum terdaftar");
        beepTitTit();
      } else if (httpResponseCode == 403) {
        if (responseBody.indexOf("EARLY_LEAVE") >= 0 || responseBody.indexOf("12:00") >= 0) {
          oledResult("DITOLAK", "Belum Jam 12", "Butuh Izin Pulang");
        } else {
          oledResult("DITOLAK", "Kartu Nonaktif", "Hubungi HRD");
        }
        beepTitTit();
      } else if (WiFi.status() != WL_CONNECTED || httpResponseCode < 0) {
        oledResult("OFFLINE", "Tidak Ada Sinyal", "Periksa koneksi");
        beepTitTit();
      } else {
        oledResult("ERROR", "Gangguan Server", ("Kode: " + String(httpResponseCode)).c_str());
        beepTitTit();
      }

      Serial.println("----------------------------------------");
      vTaskDelay(pdMS_TO_TICKS(2500));
      oledIdle();
      xSemaphoreGive(scanGate);
    }
  }
}

// ==========================================
// SETUP & LOOP
// ==========================================
void setup() {
  Serial.begin(115200);
  delay(100);

#if ESP_ARDUINO_VERSION >= ESP_ARDUINO_VERSION_VAL(3, 0, 0)
  esp_task_wdt_config_t wdt_config = {
    .timeout_ms = WDT_TIMEOUT_SEC * 1000,
    .idle_core_mask = 0,
    .trigger_panic = true
  };
  if (esp_task_wdt_reconfigure(&wdt_config) != ESP_OK) {
    esp_task_wdt_init(&wdt_config);
  }
#else
  esp_task_wdt_init(WDT_TIMEOUT_SEC, true);
#endif
  esp_task_wdt_add(NULL);

  pinMode(BUZZER_PIN, OUTPUT);

  SPI.begin();
  rfid.PCD_Init();

  Wire.begin();
  bool oledOk = display.begin(SSD1306_SWITCHCAPVCC, OLED_ADDR);
  if (oledOk) {
    display.clearDisplay();
    display.setTextColor(SSD1306_WHITE);
    drawCentered("Inisialisasi...", 28, 1);
    display.display();
  }

  connectWiFiAndSyncTime();

  if (!isTimeValid()) {
    Serial.println("Waktu NTP tidak valid! Retry dalam 30 detik...");
    enterDeepSleepFor(30, "Gagal NTP, retry singkat");
    return;
  }

  struct tm timeinfo;
  getLocalTime(&timeinfo, 1000);
  long nowSec = timeinfo.tm_hour * 3600L + timeinfo.tm_min * 60L + timeinfo.tm_sec;
  long windowEndSec;

  if (!getActiveWindow(nowSec, windowEndSec)) {
    long sleepSeconds = secondsUntilNextWindow(nowSec);
    enterDeepSleepFor(sleepSeconds, "Di luar jam operasional");
    return;
  }

  g_windowEndSec = windowEndSec;

  // Inisialisasi OTA update
  setupOTA();

  Serial.println("=== SISTEM ABSENSI SIAP ===");
  Serial.printf("Aktif sampai detik ke-%ld hari ini.\n", g_windowEndSec);

  oledIdle();

  uidQueue = xQueueCreate(5, sizeof(UidMsg));
  scanGate = xSemaphoreCreateBinary();

  if (scanGate == NULL) {
    Serial.println("Gagal membuat Semaphore!");
    esp_restart();
  }
  xSemaphoreGive(scanGate);

  xTaskCreatePinnedToCore(TaskRFID, "TaskRFID", 4096, NULL, 2, &rfidTaskHandle, 1);
  xTaskCreatePinnedToCore(TaskAttendance, "TaskAttendance", 10240, NULL, 1, &attendanceTaskHandle, 0);

  esp_task_wdt_add(rfidTaskHandle);
  esp_task_wdt_add(attendanceTaskHandle);
}

void loop() {
  esp_task_wdt_reset();

  // Handle request OTA secara responsif
  ArduinoOTA.handle();

  static unsigned long lastCheckTime = 0;
  unsigned long nowMs = millis();

  // Evaluasi jam operasional setiap 1 detik
  if (nowMs - lastCheckTime >= 1000) {
    lastCheckTime = nowMs;

    struct tm timeinfo;
    if (g_windowEndSec > 0 && getLocalTime(&timeinfo, 200)) {
      long nowSec = timeinfo.tm_hour * 3600L + timeinfo.tm_min * 60L + timeinfo.tm_sec;

      if (nowSec >= g_windowEndSec) {
        Serial.println("Jam operasional selesai.");

        vTaskDelete(rfidTaskHandle);
        vTaskDelete(attendanceTaskHandle);

        display.clearDisplay();
        display.display();

        long sleepSeconds = secondsUntilNextWindow(nowSec);
        enterDeepSleepFor(sleepSeconds, "Selesai jam operasional");
        return;
      }
    }
  }

  vTaskDelay(pdMS_TO_TICKS(2));
}
