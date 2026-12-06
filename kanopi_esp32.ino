/*
  Jemuran dengan Kanopi Otomatis Berbasis IoT
  ESP32 + Sensor Hujan (AO) + Sensor Cahaya LDR (AO) + Servo SG90
  Data dikirim ke Firebase Realtime Database lewat REST API.

  Library yang dibutuhkan (Library Manager):
    - ESP32Servo   (Kevin Harrington)
    - ArduinoJson  (Benoit Blanchon) versi 7.x
  Board: ESP32 Dev Module

  Alur program:
    setup()   : siapkan servo -> sambung WiFi -> sinkron waktu -> jalankan netTask
    loop()    : (tiap 1 detik) baca sensor -> bandingkan ambang -> gerakkan servo
    netTask() : (jalur terpisah) kirim data ke Firebase & baca perintah dari dashboard
*/

#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <ESP32Servo.h>
#include <time.h>

// ================= ISI DATA KAMU =================
const char* WIFI_SSID = "NAMA_WIFI";      // harus WiFi 2,4 GHz
const char* WIFI_PASS = "PASSWORD_WIFI";
// URL database dari Firebase, TANPA garis miring di akhir
const String DB_URL = "https://NAMA-PROJECT-default-rtdb.asia-southeast1.firebasedatabase.app";
// =================================================

// ---------- Pin ----------
const int PIN_RAIN  = 34;   // AO sensor hujan
const int PIN_LDR   = 35;   // AO sensor cahaya
const int PIN_SERVO = 18;   // sinyal servo

// Sudut servo SG90 180 derajat
const int POS_BUKA  = 180;
const int POS_TUTUP = 90;

// Ubah ke false jika di modul LDR-mu nilai MAKIN KECIL saat gelap
const bool LDR_GELAP_NILAI_BESAR = true;

// Ambang awal (bisa diubah dari dashboard web)
int ambangHujan = 2500;   // nilai rain < ambang => HUJAN (basah = nilai kecil)
int ambangGelap = 2500;   // nilai LDR melewati ambang => GELAP

// Waktu (ms)
const unsigned long JEDA_GERAK  = 3000;   // jeda minimal antar gerakan servo (mode Auto)
const unsigned long SYNC_MS     = 3000;   // seberapa sering sinkron dengan Firebase
const unsigned long RIWAYAT_MS  = 30000;  // seberapa sering simpan riwayat untuk grafik

Servo servo;
WiFiClientSecure client;
int gagalBeruntun = 0;

// ---------- Status sistem ----------
bool atapTertutup  = false;   // posisi kanopi saat ini
bool autoMode      = true;    // true = otomatis, false = manual dari dashboard
bool perintahTutup = false;   // perintah manual dari dashboard (true = tutup)

int rainVal = 0, ldrVal = 0;
String cuaca = "-", statusKanopi = "-";
SemaphoreHandle_t mtx;   // melindungi String yang dipakai dua jalur kerja (loop & netTask)

unsigned long tBaca = 0, tGerak = 0, tWifi = 0;

// ---------- Utilitas ----------

// Membaca sensor 10 kali lalu dirata-rata agar nilai lebih stabil (mengurangi noise)
int bacaRata(int pin) {
  long total = 0;
  for (int i = 0; i < 10; i++) { total += analogRead(pin); delay(2); }
  return total / 10;
}

// Mengirim permintaan HTTPS ke Firebase Realtime Database (REST API).
// Mengembalikan isi balasan, "ok" untuk balasan kosong yang sukses, atau "" jika gagal.
String fbRequest(const char* method, const String& path, const String& body = "") {
  String res = "";
  if (WiFi.status() != WL_CONNECTED) return res;

  // print=silent: Firebase tidak mengirim balasan panjang untuk perintah tulis
  String url = DB_URL + path + ".json";
  if (String(method) != "GET") url += "?print=silent";

  // Koneksi baru tiap permintaan (tanpa reuse) + 1x ulang kalau gagal
  for (int percobaan = 0; percobaan < 2; percobaan++) {
    client.stop();
    HTTPClient h;
    h.setReuse(false);
    h.setConnectTimeout(4000);
    h.setTimeout(5000);
    if (!h.begin(client, url)) continue;
    h.addHeader("Content-Type", "application/json");
    int code = h.sendRequest(method, body);
    if (code > 0 && code < 300) {
      res = h.getString();
      if (res.length() == 0) res = "ok";   // respons kosong (print=silent) tetap dianggap sukses
      h.end();
      gagalBeruntun = 0;
      return res;
    }
    Serial.printf("Firebase %s %s -> %d (percobaan %d)\n", method, path.c_str(), code, percobaan + 1);
    h.end();
    delay(300);
  }

  // Gagal terus: sambung ulang WiFi
  if (++gagalBeruntun >= 6) {
    Serial.println("Terlalu banyak gagal, sambung ulang WiFi...");
    WiFi.disconnect();
    delay(200);
    WiFi.reconnect();
    gagalBeruntun = 0;
  }
  return "";
}

// Menggerakkan servo hanya jika posisi yang diminta berbeda dari posisi sekarang.
// paksa = true  : abaikan jeda (dipakai di mode manual)
void gerakAtap(bool tutup, bool paksa = false) {
  if (tutup == atapTertutup) return;                      // sudah di posisi itu
  if (!paksa && millis() - tGerak < JEDA_GERAK) return;   // cegah bolak-balik cepat

  servo.write(tutup ? POS_TUTUP : POS_BUKA);
  atapTertutup = tutup;
  tGerak = millis();
  Serial.println(tutup ? ">> Kanopi MENUTUP" : ">> Kanopi MEMBUKA");
}

// Sinkronisasi dua arah dengan Firebase:
//   naik  : data sensor & status  -> /kanopi/sensor
//   turun : perintah dashboard    <- /kanopi/kontrol (auto, perintah, ambang)
void syncFirebase() {
  // 1) kirim data sensor
  String c, s;
  xSemaphoreTake(mtx, portMAX_DELAY);
  c = cuaca;
  s = statusKanopi;
  xSemaphoreGive(mtx);

  JsonDocument d;
  d["ldr"]      = ldrVal;
  d["rain"]     = rainVal;
  d["cuaca"]    = c;
  d["status"]   = s;
  d["tertutup"] = atapTertutup;
  d["ts"]       = (long)time(nullptr);        // cap waktu (detik) untuk indikator Online di dashboard
  String body;
  serializeJson(d, body);
  fbRequest("PATCH", "/kanopi/sensor", body);

  // 2) ambil kontrol dari dashboard
  String r = fbRequest("GET", "/kanopi/kontrol");
  if (r == "ok") return;   // tidak ada data (jangan dianggap kontrol)
  if (r == "null") {       // pertama kali: isi nilai awal
    fbRequest("PUT", "/kanopi/kontrol",
      "{\"auto\":true,\"perintah\":\"buka\",\"ambangHujan\":2500,\"ambangGelap\":2500}");
    return;
  }
  if (r.length() == 0) return;

  JsonDocument k;
  if (deserializeJson(k, r)) return;
  autoMode      = k["auto"] | true;
  perintahTutup = String(k["perintah"] | "buka") == "tutup";
  ambangHujan   = k["ambangHujan"] | ambangHujan;
  ambangGelap   = k["ambangGelap"] | ambangGelap;
}

// Menyimpan satu titik data ke /kanopi/riwayat (dipakai untuk grafik di dashboard)
void kirimRiwayat() {
  JsonDocument d;
  d["t"]    = (long)time(nullptr);
  d["ldr"]  = ldrVal;
  d["rain"] = rainVal;
  String body;
  serializeJson(d, body);
  fbRequest("POST", "/kanopi/riwayat", body);
}

// ---------- Jalur kerja Firebase (core 0) ----------
// Semua urusan internet ada di sini, jadi sensor & servo di loop() tidak ikut tertahan.
void netTask(void*) {
  unsigned long tS = 0, tR = 0;
  for (;;) {
    if (WiFi.status() == WL_CONNECTED) {
      if (millis() - tS >= SYNC_MS)    { tS = millis(); syncFirebase(); }
      if (millis() - tR >= RIWAYAT_MS) { tR = millis(); kirimRiwayat(); }
    }
    vTaskDelay(100 / portTICK_PERIOD_MS);
  }
}

// ---------- Setup ----------
void setup() {
  Serial.begin(115200);
  mtx = xSemaphoreCreateMutex();
  analogReadResolution(12);       // ADC 12 bit => nilai 0 - 4095

  // Siapkan servo dan letakkan di posisi BUKA
  ESP32PWM::allocateTimer(0);
  servo.setPeriodHertz(50);
  servo.attach(PIN_SERVO, 500, 2400);
  servo.write(POS_BUKA);

  // Sambung ke WiFi
  Serial.printf("Menyambung WiFi %s ", WIFI_SSID);
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);   // matikan hemat daya WiFi agar koneksi stabil
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  while (WiFi.status() != WL_CONNECTED) { delay(500); Serial.print("."); }
  Serial.println("\nWiFi tersambung. IP: " + WiFi.localIP().toString());

  // Sinkron waktu (NTP) agar cap waktu data benar
  client.setInsecure();  // cukup untuk keperluan prototipe (sertifikat server tidak diverifikasi)
  configTime(0, 0, "pool.ntp.org", "time.google.com");
  unsigned long mulai = millis();
  while (time(nullptr) < 1700000000 && millis() - mulai < 8000) delay(200);

  // Jalankan tugas jaringan di core 0 (loop() berjalan di core 1)
  xTaskCreatePinnedToCore(netTask, "net", 16384, NULL, 1, NULL, 0);
}

// ---------- Loop ----------
void loop() {
  // Coba sambung ulang WiFi jika terputus
  if (WiFi.status() != WL_CONNECTED && millis() - tWifi > 10000) {
    WiFi.reconnect();
    tWifi = millis();
  }

  // Baca sensor + logika otomatis (tetap jalan walau internet putus)
  if (millis() - tBaca >= 1000) {
    tBaca = millis();

    rainVal = bacaRata(PIN_RAIN);
    ldrVal  = bacaRata(PIN_LDR);

    // Bandingkan dengan ambang batas
    bool hujan = (rainVal < ambangHujan);
    bool gelap = LDR_GELAP_NILAI_BESAR ? (ldrVal > ambangGelap) : (ldrVal < ambangGelap);

    // Kondisi cuaca (4 kemungkinan) untuk ditampilkan di dashboard
    String cu;
    if (hujan && gelap)        cu = "GELAP HUJAN";
    else if (hujan && !gelap)  cu = "TERANG HUJAN";
    else if (!hujan && gelap)  cu = "GELAP KERING";
    else                       cu = "TERANG KERING";

    if (autoMode) {
      // Tutup kalau hujan ATAU gelap, buka hanya kalau terang kering
      bool tutup = hujan || gelap;
      gerakAtap(tutup);
    } else {
      // Mode manual: ikuti perintah Open/Close dari dashboard
      gerakAtap(perintahTutup, true);
    }

    String st = String(autoMode ? "Auto: " : "Manual: ") +
                (atapTertutup ? "Sudah TERTUTUP" : "Sudah TERBUKA");

    xSemaphoreTake(mtx, portMAX_DELAY);
    cuaca = cu;
    statusKanopi = st;
    xSemaphoreGive(mtx);

    Serial.printf("LDR=%d RAIN=%d | %s | %s | RSSI=%d dBm\n",
                  ldrVal, rainVal, cu.c_str(), st.c_str(), WiFi.RSSI());
  }
}