# Jemuran dengan Kanopi Pelindung Otomatis Berbasis IoT

Prototipe jemuran dengan kanopi yang menutup otomatis saat **hujan atau gelap** dan membuka saat **kering dan terang**.
Status dan kendali jarak jauh lewat **web dashboard** yang terhubung ke **Firebase Realtime Database**.

## Fitur
- Mode **Auto**: kanopi menutup jika sensor hujan basah **atau** sensor cahaya gelap, membuka jika kering dan terang.
- Mode **Manual**: tombol Open / Close dari dashboard.
- Dashboard: nilai sensor, kondisi cuaca, status kanopi, slider ambang (kalibrasi), grafik riwayat.
- Logika otomatis tetap berjalan walau internet terputus.

## Perangkat keras
| Komponen | Pin ESP32 | Tegangan |
|---|---|---|
| Sensor hujan (modul) AO | GPIO 34 | 3,3 V |
| Sensor cahaya LDR (modul) AO | GPIO 35 | 3,3 V |
| Servo SG90 sinyal | GPIO 18 | sinyal 3,3 V |
| Servo SG90 V+ | VIN | 5 V |
| Semua GND | GND | 0 V |

## Struktur repositori
```
esp32/kanopi_esp32/
    kanopi_esp32.ino      program ESP32
web/
    index.html            web dashboard
```

## Cara memakai
### 1. ESP32
1. Install **Arduino IDE 2.x** dan board **esp32 by Espressif Systems**.
2. Install library: **ESP32Servo** dan **ArduinoJson (versi 7.x)**.
3. Pilih board **ESP32 Dev Module**, lalu Upload.

### 2. Firebase
1. Buat project di Firebase Console, aktifkan **Realtime Database** (lokasi Singapore).
2. Isi **Rules** (untuk prototipe):
   ```json
   { "rules": { ".read": true, ".write": true } }
   ```
   Catatan keamanan: aturan ini terbuka dan hanya untuk prototipe. Untuk penggunaan nyata, tambahkan autentikasi.
3. Daftarkan aplikasi web, lalu salin `firebaseConfig`.

### 3. Web dashboard
1. Buka `web/index.html`, isi `firebaseConfig` dengan nilai dari Firebase.
2. Buka file di browser, atau hosting lewat Firebase Hosting / Netlify.

## Struktur data Firebase
```
kanopi/
  sensor/   ldr, rain, cuaca, status, tertutup, ts   (ditulis ESP32)
  kontrol/  auto, perintah, ambangHujan, ambangGelap (ditulis dashboard)
  riwayat/  {t, ldr, rain}                           (ditulis ESP32 tiap 30 detik)
```

## Keamanan
- Jangan menulis password WiFi, URL database asli, atau konfigurasi Firebase asli di file yang diunggah.

## Anggota kelompok 17
- Amelia Azzahra Putri (2411102441102)
- Aulia Neha Iswantoro (2411102441121)
- Meydina Friska Nandini (2411102441118)
- Zafirah Aliyah Putri (2411102441230)