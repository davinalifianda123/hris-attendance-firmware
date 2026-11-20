# 📡 HRIS Attendance IoT Firmware (ESP32)

Repositori firmware mikrokontroler **ESP32** untuk mesin absensi RFID tap terintegrasi dengan backend **HRIS API**. Dilengkapi dengan layar OLED SSD1306, RFID RC522, Buzzer feedback, sinkronisasi NTP, FreeRTOS multitasking, Deep Sleep hemat daya, dan fitur **OTA (Over-The-Air) Wireless Update**.

---

## 🔌 Hardware & Pinout Wiring

| Komponen | Pin Komponen | Pin ESP32 (GPIO) | Keterangan |
| :--- | :--- | :--- | :--- |
| **RFID RC522** | SDA / SS | **GPIO 5** | SPI Chip Select |
| | SCK | **GPIO 18** | SPI Clock |
| | MOSI | **GPIO 23** | SPI Data Out to Slave |
| | MISO | **GPIO 19** | SPI Data In from Slave |
| | RST | **GPIO 4** | Reset |
| | GND | **GND** | Ground |
| | 3.3V | **3.3V** | Power (⚠️ Wajib 3.3V, bukan 5V) |
| **OLED SSD1306** | SDA | **GPIO 21** | I2C Data |
| | SCL | **GPIO 22** | I2C Clock |
| | VCC | **3.3V / 5V** | Power |
| | GND | **GND** | Ground |
| **Buzzer** | VCC / (+) | **GPIO 15** | PWM Tone |
| | GND / (-) | **GND** | Ground |

---

## 📦 Library Arduino IDE yang Dibutuhkan

Pastikan library berikut sudah terinstal melalui **Library Manager** di Arduino IDE:
1. **MFRC522** by *GithubCommunity*
2. **Adafruit SSD1306** by *Adafruit*
3. **Adafruit GFX Library** by *Adafruit*
4. **ArduinoOTA** (Sudah otomatis terpasang dalam board package ESP32)

---

## ⚙️ Konfigurasi Proyek

1. Masuk ke direktori sketch:
   `src/esp32-attendance/`
2. Salin template `config.h.example` menjadi `config.h`:
   ```bash
   cp config.h.example config.h
   ```
3. Buka `config.h` dan sesuaikan parameter berikut:
   * `WIFI_SSID` & `WIFI_PASSWORD`: Jaringan Wi-Fi kantor
   * `SERVER_URL`: Endpoint API absensi (misal: `https://your-api.com/api/v1/attendances/tap`)
   * `DEVICE_CODE` & `DEVICE_SECRET`: Kredensial perangkat absensi terdaftar
   * `OTA_HOSTNAME` & `OTA_PASSWORD`: Nama perangkat & password saat upload wireless

> [!NOTE]
> File `config.h` sudah otomatis diabaikan oleh `.gitignore` sehingga data kredensial tidak akan bocor ke GitHub.

---

## 🚀 Panduan Flashing & Update Firmware

### 1. Flashing Pertama Kali (Menggunakan Kabel USB)
1. Buka file `src/esp32-attendance/esp32-attendance.ino` di Arduino IDE.
2. Atur konfigurasi board:
   * **Board:** `ESP32 Dev Module` (atau sesuai model ESP32 Anda)
   * **Upload Speed:** `921600` (atau `115200`)
   * **Partition Scheme:** 👉 **`Minimal SPIFFS (1.9MB APP with OTA/190KB SPIFFS)`**  
     *(⚠️ WAJIB: Jangan pilih No OTA!)*
   * **Port:** Pilih port USB COM perangkat Anda (misal `COM3`)
3. Klik tombol **Upload** (tanda panah).

### 2. Update Kodingan Berikutnya (Wireless via OTA)
1. Hubungkan laptop ke Wi-Fi yang sama dengan perangkat absensi.
2. Di Arduino IDE, buka menu **Tools > Port**.
3. Pilih port di bawah kategori **Network Ports**:
   * Contoh: 👉 `esp32-absen-tng at 192.168.1.xxx`
4. Pastikan **Partition Scheme** tetap di `Minimal SPIFFS (1.9MB APP with OTA/...)`.
5. Klik tombol **Upload**.
6. Saat diminta password, masukkan password OTA Anda (default: `admin123`).
7. Layar OLED pada alat absensi akan menampilkan progress persentase update dan me-restart secara otomatis!
