#include <Arduino.h>  
#include <WiFi.h>
#include <WebServer.h>
#include <Wire.h>
#include <Adafruit_MCP9808.h>
#include <EEPROM.h>
#include <time.h> 
#include <RTClib.h>
// --- PZEM KÜTÜPHANESİ EKLENDİ ---
#include <PZEM004Tv30.h> 

RTC_DS3231 rtc;
bool rtcOK = false;

// --- PIN TANIMLAMALARI ---
#define SDA_PIN 8
#define SCL_PIN 9
#define RELAY_PIN 4
#define EEPROM_SIZE 16

// --- PZEM PINLERİ (ESP32 Serial2) ---
#define PZEM_RX_PIN 16
#define PZEM_TX_PIN 17
#define PZEM_SERIAL Serial2

// 🔐 Giriş bilgileri
const char* USERNAME = "Priz";
const char* PASSWORD = "1234";

// 🌐 Wi-Fi bilgileri
const char* STA_SSID = "Phones";
const char* STA_PASS = "1234yunus";
const char* AP_SSID  = "AkilliPriz_AP";
const char* AP_PASS  = "12345678";

// --- NESNELER ---
Adafruit_MCP9808 tempsensor = Adafruit_MCP9808();
WebServer server(80);
PZEM004Tv30 pzem(PZEM_SERIAL, PZEM_RX_PIN, PZEM_TX_PIN);

// --- DEĞİŞKENLER ---
bool loggedIn = false;
bool relayState = false;
float tempC = 0;
unsigned long timerStopAt = 0;
bool timerActive = false;
unsigned long relayOnTime = 0;
unsigned long totalOnDuration = 0;

// PZEM Değişkenleri (Gerçek Veriler)
float liveVoltage = 0.0;
float liveCurrent = 0.0;
float livePower = 0.0;
float liveEnergy = 0.0;

// 🌡 Test için sıcaklık limiti
const float TEMP_LIMIT = 30.0;

// 🌍 NTP ayarları
const char* ntpServer = "pool.ntp.org";
const long gmtOffset_sec = 3 * 3600; // Türkiye GMT+3
const int daylightOffset_sec = 0;

// Gün isimleri
String daysOfWeek[7] = {"Pazar","Pazartesi","Salı","Çarşamba","Perşembe","Cuma","Cumartesi"};

// 📊 Kullanım raporu için yapı
struct UsageLog {
  String tarih;
  float sicaklik;
  float akim;
  float gerilim;
  float guc;
  unsigned long sure;
  String sicaklikRaporu;
};

// 🆕 Haftalık ve aylık özetler için yapılar
struct Summary {
  String tarih;
  float ortSicaklik;
  float ortGuc;
  unsigned long toplamSure;
};

UsageLog logs[6];
int logIndex = 0;
unsigned long lastLog = 0;

Summary haftalik[5];
Summary aylik[12];
int haftaIndex = 0;
int ayIndex = 0;
int currentDay = -1;
int currentWeek = -1;
int currentMonth = -1;
int weekDayCounter = 0;
int monthDayCounter = 0;
int lastSavedDay = -1;

// Tarih takibi
int lastDateKey = -1;
int lastWeekKey = -1;

// Ortalamalar
float weekSumTemp = 0, weekSumPower = 0;
uint32_t weekCount = 0;
float monthSumTemp = 0, monthSumPower = 0;
uint32_t monthCount = 0;

unsigned long lastSummaryActiveSec = 0;

// 📅 Saat ve tarih fonksiyonu
String getDateTime() {
  if (!rtcOK) return "RTC YOK";
  DateTime now = rtc.now();
  const char* aylar[12] = {"Ocak","Subat","Mart","Nisan","Mayis","Haziran","Temmuz","Agustos","Eylul","Ekim","Kasim","Aralik"};
  const char* gunler[7] = {"Pazar","Pazartesi","Sali","Carsamba","Persembe","Cuma","Cumartesi"};
  char buffer[96];
  snprintf(buffer, sizeof(buffer), "%02d %s %d - %02d:%02d %s",
           now.day(), aylar[now.month() - 1], now.year(),
           now.hour(), now.minute(), gunler[now.dayOfTheWeek()]);
  return String(buffer);
}

// ===================================================
// ⚡ PZEM OKUMA FONKSİYONU (YENİ)
// ===================================================
void readPZEM() {
  float v = pzem.voltage();
  float c = pzem.current();
  float p = pzem.power();
  float e = pzem.energy();

  // Eğer sensör AC elektriğe bağlı değilse "NaN" döner, bunları 0 yapalım
  if(isnan(v)) liveVoltage = 0.0; else liveVoltage = v;
  if(isnan(c)) liveCurrent = 0.0; else liveCurrent = c;
  if(isnan(p)) livePower   = 0.0; else livePower   = p;
  if(isnan(e)) liveEnergy  = 0.0; else liveEnergy  = e;
}

// ===================================================
// 🧾 RAPORU GÜNCELLEME (PZEM ENTEGRELİ)
// ===================================================
// ===================================================
// 🧾 RAPOR GÜNCELLEME (HAFTA NO DÜZELTİLDİ)
// ===================================================
void updateLog() {
  // 1. Önce PZEM verilerini alalım
  float akim = liveCurrent;
  float gerilim = liveVoltage;
  float guc = livePower;

  // 2. Aktif süreyi hesapla
  unsigned long activeMs = totalOnDuration;
  if (relayState) activeMs += (millis() - relayOnTime);
  unsigned long activeSecNow = activeMs / 1000;

  // 3. Tarih ve Saat Bilgisi Al
  DateTime now = rtc.now();

  // 4. HAFTA NUMARASINI HESAPLA (Yılın kaçıncı günü / 7)
  int daysInMonth[] = {31,28,31,30,31,30,31,31,30,31,30,31};
  if (now.year() % 4 == 0) daysInMonth[1] = 29; // Artık yıl kontrolü
  
  int dayOfYear = now.day();
  for (int i = 0; i < now.month() - 1; i++) {
    dayOfYear += daysInMonth[i];
  }
  int weekNum = (dayOfYear / 7) + 1; // İşte gerçek hafta numarası!

  // 5. Günlük log güncelle
  logs[logIndex].tarih = getDateTime();
  logs[logIndex].sicaklik = tempC;
  logs[logIndex].akim = akim;
  logs[logIndex].gerilim = gerilim;
  logs[logIndex].guc = guc;
  logs[logIndex].sure = activeSecNow;
  logs[logIndex].sicaklikRaporu = (tempC > TEMP_LIMIT) ? "⚠ 30°C aşıldı — " + getDateTime() : "✅ Normal";

  // 6. Haftalık/Aylık fark hesabı
  unsigned long deltaSec = 0;
  if (activeSecNow >= lastSummaryActiveSec) deltaSec = activeSecNow - lastSummaryActiveSec;
  lastSummaryActiveSec = activeSecNow;

  // --- HAFTALIK (DÜZELTİLEN KISIM) ---
  weekSumTemp  += tempC;
  weekSumPower += guc;
  weekCount++;
  
  // Artık "Hafta 0" yazmayacak, hesaplanan gerçek numarayı yazacak:
  haftalik[0].tarih = "Hafta " + String(weekNum); 
  
  haftalik[0].ortSicaklik = (weekCount ? (weekSumTemp / weekCount) : 0);
  haftalik[0].ortGuc      = (weekCount ? (weekSumPower / weekCount) : 0);
  haftalik[0].toplamSure += deltaSec;

  // --- AYLIK ---
  monthSumTemp  += tempC;
  monthSumPower += guc;
  monthCount++;
  aylik[0].tarih = String(now.month()) + ". Ay"; // Ay numarasını direkt saatten al
  aylik[0].ortSicaklik = (monthCount ? (monthSumTemp / monthCount) : 0);
  aylik[0].ortGuc      = (monthCount ? (monthSumPower / monthCount) : 0);
  aylik[0].toplamSure += deltaSec;

  lastLog = millis();
}

// ===================================================
// 🔧 RÖLE KONTROL
// ===================================================
void updateRelay(bool state) {
  relayState = state;
  
  // --- MANTIK DÜZELTİLDİ ---
  // AÇ denilince LOW, KAPAT denilince HIGH gidecek.
  if (relayState) {
    digitalWrite(RELAY_PIN, LOW);  // AÇ KOMUTU
    relayOnTime = millis();
    Serial.println("⚙ Röle AÇILDI (LOW) ✅");
  } 
  else {
    digitalWrite(RELAY_PIN, HIGH); // KAPAT KOMUTU
    
    // Süre hesaplama kısmı
    if (relayOnTime > 0) {
      totalOnDuration += millis() - relayOnTime;
      relayOnTime = 0;
      EEPROM.put(0, totalOnDuration);
      EEPROM.commit();
    }
    Serial.println("⚙ Röle KAPATILDI (HIGH) ❌");
  }
  
  readPZEM(); 
  updateLog();
}

// ⏱ SAAT FORMATLAMA (GÜNCELLENDİ: SAAT - DAKİKA - SANİYE)
String formatTime(unsigned long ms) {
  unsigned long totalSeconds = ms / 1000;
  unsigned long hours = totalSeconds / 3600;
  unsigned long minutes = (totalSeconds % 3600) / 60;
  unsigned long seconds = totalSeconds % 60;
  
  char buffer[32];
  // Çıktı formatı: "01 sa 15 dk 30 sn"
  snprintf(buffer, sizeof(buffer), "%02lu sa %02lu dk %02lu sn", hours, minutes, seconds);
  return String(buffer);
}

// ===================================================
// 🖥 DASHBOARD VE HTML FONKSİYONLARI
// ===================================================
// (Bu kısımlar değişmedi, sadece handleData içine güç verisi eklendi)

String getDashboard() {
  String html = R"rawliteral(
<!DOCTYPE html>
<html>
<head>
<meta charset='utf-8'>
<meta name='viewport' content='width=device-width,initial-scale=1'>
<title>Akıllı Priz</title>
<style>
body{font-family:Arial;text-align:center;background:#f9f9f9;margin:0;padding:20px;}
.card{background:white;border-radius:12px;padding:20px;box-shadow:0 0 10px rgba(0,0,0,0.1);}
button{padding:10px 25px;margin:8px;font-size:18px;border:none;border-radius:8px;cursor:pointer;}
.btnOn{background:#4CAF50;color:white;}
.btnOff{background:#f44336;color:white;}
.btnReset{background:#ff9800;color:white;}
.statusOn{color:#4CAF50;font-weight:bold;}
.statusOff{color:#f44336;font-weight:bold;}
.warning{color:#ff5722;font-weight:bold;font-size:18px;}
input{padding:6px;width:80px;margin:5px;}
</style>
<script>
function updateData(){
  fetch('/data').then(r=>r.json()).then(d=>{
    document.getElementById('temp').innerHTML=d.temp.toFixed(1)+" °C";
    document.getElementById('relay').innerHTML=d.relay?"<span class='statusOn'>AÇIK</span>":"<span class='statusOff'>KAPALI</span>";
    document.getElementById('activeTime').innerHTML=d.activeTime;
    document.getElementById('remaining').innerHTML=d.remaining;
    document.getElementById('warning').innerHTML=d.warning;
    if(document.getElementById('power')) document.getElementById('power').innerHTML=d.power.toFixed(1)+" W";
    
    // YENİ EKLENEN KISIM: Ürün Durumu
    document.getElementById('plugStatus').innerHTML=d.plugStatus;
  });
}
function updateClock(){
  fetch('/time').then(r=>r.text()).then(t=>{
    document.getElementById('datetime').innerHTML=t;
  });
}
setInterval(updateData,1000);
setInterval(updateClock,1000);
window.onload=function(){ updateData(); updateClock(); }
</script>
</head>
<body>
<div class='card'>
<h2>📅 <span id='datetime'>Yükleniyor...</span></h2>

<h3 id='plugStatus' style='font-size:22px; border:2px solid #ddd; padding:10px; border-radius:10px;'>--</h3>

<h2>🌡 Sıcaklık: <span id='temp'>--</span></h2>
<h3>⚡ Anlık Güç: <span id='power'>0.0 W</span></h3>
<h3>⚙ Röle Durumu: <span id='relay'>--</span></h3>
<p id='warning' class='warning'></p>

<form action='/on' method='POST'><button class='btnOn'>AÇ</button></form>
<form action='/off' method='POST'><button class='btnOff'>KAPAT</button></form>
<form action='/timer' method='POST'>
<p><b>Zamanlayıcı Ayarla:</b></p>
Saat: <input type='number' name='hours' min='0' max='12' value='0'>
Dakika: <input type='number' name='minutes' min='0' max='59' value='0'>
<button>Başlat</button>
</form>
<form action='/reset' method='POST'><button class='btnReset'>🔄 SÜREYİ SIFIRLA</button></form>
<form action='/table'><button style='background:#2196F3;color:white;padding:10px 25px;border:none;border-radius:8px;'>📊 Kullanım Raporu</button></form>
<p>⏱ Toplam Açık Kalma Süresi: <b><span id='activeTime'>--</span></b></p>
<p>🕒 Kalan Süre: <span id='remaining'>--</span></p>
</div>
</body>
</html>
)rawliteral";
  return html;
}

String getLoginPage() {
  String html = R"rawliteral(
<!DOCTYPE html>
<html>
<head><meta charset='utf-8'><title>Giriş</title>
<style>
body{font-family:Arial;text-align:center;background:#f9f9f9;padding-top:100px;}
input{padding:10px;margin:10px;width:200px;font-size:16px;}
button{padding:10px 25px;font-size:16px;border:none;background:#2196F3;color:white;border-radius:8px;cursor:pointer;}
.card{background:white;display:inline-block;padding:30px;border-radius:12px;box-shadow:0 0 10px rgba(0,0,0,0.1);}
</style>
</head>
<body>
<div class='card'>
<h2>🔐 Akıllı Priz Girişi</h2>
<form action='/login' method='POST'>
<input name='user' placeholder='Kullanıcı Adı'><br>
<input type='password' name='pass' placeholder='Şifre'><br>
<button type='submit'>GİRİŞ</button>
</form>
</div>
</body>
</html>
)rawliteral";
  return html;
}

void handleRoot() {
  if (!loggedIn) { 
    server.send(200, "text/html; charset=utf-8", getLoginPage());
    return; 
  }
  server.send(200, "text/html; charset=utf-8", getDashboard());
}

void handleLogin() {
  if (server.hasArg("user") && server.hasArg("pass")) {
    if (server.arg("user") == USERNAME && server.arg("pass") == PASSWORD) {
      loggedIn = true;
      server.sendHeader("Location", "/", true);
      server.send(302, "text/plain", "Giriş başarılı");
      return;
    }
  }
  server.send(200, "text/html; charset=utf-8", "<h3>❌ Hatalı giriş! <a href='/'>Tekrar dene</a></h3>");
}

void handleTable() { 
  String html = R"rawliteral(
<!DOCTYPE html>
<html lang='tr'>
<head>
<meta charset='utf-8'>
<title>📊 Canlı Kullanım Raporu</title>
<meta name='viewport' content='width=device-width, initial-scale=1'>
<style>
body{font-family:Arial;text-align:center;background:#f9f9f9;margin:0;padding:20px;}
h2{color:#333;}
h3{color:#444;margin-top:30px;}
table{border-collapse:collapse;margin:auto;width:95%;text-align:center;}
th,td{border:1px solid #999;padding:6px;}
th{background:#2196F3;color:white;}
tr:nth-child(even){background:#f2f2f2;}
</style>
<script>
// Saniyeyi "Sa Dk Sn" formatına çeviren yardımcı fonksiyon
function fmtSec(s) {
  let h = Math.floor(s / 3600);
  let m = Math.floor((s % 3600) / 60);
  let sc = s % 60;
  return (h < 10 ? "0"+h : h) + " sa " + (m < 10 ? "0"+m : m) + " dk " + (sc < 10 ? "0"+sc : sc) + " sn";
}

async function updateReport(){
  try {
    const res = await fetch('/data');
    const d = await res.json();
    document.getElementById('tempNow').textContent = d.temp.toFixed(1) + " °C";
    document.getElementById('relayNow').textContent = d.relay ? "AÇIK" : "KAPALI";
    document.getElementById('timeNow').textContent = d.activeTime; // Ana ekrandan gelen formatlı veri
    
    // PZEM Verileri
    if(document.getElementById('voltNow')) {
       document.getElementById('voltNow').textContent = d.voltage.toFixed(1) + " V";
       document.getElementById('currNow').textContent = d.current.toFixed(2) + " A";
       document.getElementById('powNow').textContent  = d.power.toFixed(1) + " W";
    }

    // Günlük Loglar
    const logsRes = await fetch('/logs');
    const logsData = await logsRes.json();
    let rows = "";
    logsData.logs.forEach(l => {
      rows += `<tr>
        <td>${l.tarih}</td>
        <td>${l.sicaklik.toFixed(1)}</td>
        <td>${l.akim.toFixed(2)}</td>
        <td>${l.gerilim.toFixed(1)}</td>
        <td>${l.guc.toFixed(1)}</td>
        <td>${fmtSec(l.sure)}</td> 
        <td>${l.sicaklikRaporu}</td>
      </tr>`;
    });
    document.getElementById("logTable").innerHTML = rows;

    // Haftalık
    const w = await fetch('/weekly').then(r => r.json());
    document.getElementById("weeklyRow").innerHTML = `<td>${w.tarih}</td><td>${w.ortSicaklik.toFixed(1)}</td><td>${w.ortGuc.toFixed(1)}</td><td>${fmtSec(w.toplamSure)}</td>`;

    // Aylık
    const m = await fetch('/monthly').then(r => r.json());
    document.getElementById("monthlyRow").innerHTML = `<td>${m.tarih}</td><td>${m.ortSicaklik.toFixed(1)}</td><td>${m.ortGuc.toFixed(1)}</td><td>${fmtSec(m.toplamSure)}</td>`;
  } catch(e) { console.error(e); }
}
setInterval(updateReport, 1000);
window.onload = updateReport;
</script>
</head>
<body>
<h2>📊 Canlı Kullanım Raporu</h2>
<p>
🌡 <b id='tempNow'>--</b> | ⚙ <b id='relayNow'>--</b> | ⏱ <b id='timeNow'>--</b><br>
⚡ <b id='voltNow'>--</b> | 🔌 <b id='currNow'>--</b> | 💡 <b id='powNow'>--</b>
</p>

<h3>📅 Günlük Kayıtlar</h3>
<table>
<thead>
<tr><th>Tarih</th><th>Sıcaklık (°C)</th><th>Akım (A)</th><th>Gerilim (V)</th><th>Güç (W)</th><th>Süre</th><th>Rapor</th></tr>
</thead>
<tbody id='logTable'><tr><td colspan='7'>Veri yükleniyor...</td></tr></tbody>
</table>

<h3>🗓 Haftalık Özet</h3>
<table>
<thead><tr><th>Hafta</th><th>Ort. Sıcaklık</th><th>Ort. Güç</th><th>Toplam Süre</th></tr></thead>
<tbody id='weeklyRow'></tbody>
</table>

<h3>📆 Aylık Özet</h3>
<table>
<thead><tr><th>Ay</th><th>Ort. Sıcaklık</th><th>Ort. Güç</th><th>Toplam Süre</th></tr></thead>
<tbody id='monthlyRow'></tbody>
</table>
</body>
</html>
)rawliteral";
  server.send(200, "text/html; charset=utf-8", html);
}

void handleData() {
  unsigned long activeDuration = totalOnDuration;
  if (relayState) activeDuration += millis() - relayOnTime;
  unsigned long remaining = 0;
  if (timerActive && timerStopAt > millis()) remaining = (timerStopAt - millis()) / 1000;

  String warning = "";
  if (!isnan(tempC) && tempC > TEMP_LIMIT) {
    warning = "⚠ Aşırı sıcaklık! Röle otomatik kapatıldı.";
  }

  // --- YENİ EKLENEN MANTIK ---
  // Eğer akım 0.02 Amperden büyükse cihaz takılıdır.
  String statusText;
  if (liveCurrent > 0.02) {
    statusText = "<span style='color:green'>✅ ÜRÜN TAKILI</span>";
  } else {
    statusText = "<span style='color:gray'>❌ ÜRÜN TAKILI DEĞİL</span>";
  }

  // JSON içine 'plugStatus' alanını ekledik
  char json[1024]; // Boyutu biraz arttırdım garanti olsun
  snprintf(json, sizeof(json),
    "{\"temp\":%.2f,\"relay\":%s,\"activeTime\":\"%s\",\"remaining\":\"%02lu dk %02lu sn\",\"warning\":\"%s\",\"voltage\":%.1f,\"current\":%.2f,\"power\":%.1f,\"plugStatus\":\"%s\"}",
    tempC, relayState ? "true" : "false",
    formatTime(activeDuration).c_str(),
    remaining / 60, remaining % 60,
    warning.c_str(),
    liveVoltage, liveCurrent, livePower,
    statusText.c_str()); // <-- Yeni metni buraya koyduk
    
  server.send(200, "application/json", json);
}

void handleOn() { updateRelay(true); server.sendHeader("Location", "/", true); server.send(302, ""); }
void handleOff() { updateRelay(false); server.sendHeader("Location", "/", true); server.send(302, ""); }

void handleReset() {
  totalOnDuration = 0;
  EEPROM.put(0, totalOnDuration);
  EEPROM.commit();
  Serial.println("🔄 Süre sıfırlandı!");
  server.sendHeader("Location", "/", true);
  server.send(302, "");
}

void handleTimer() {
  int hours = server.hasArg("hours") ? server.arg("hours").toInt() : 0;
  int minutes = server.hasArg("minutes") ? server.arg("minutes").toInt() : 0;
  unsigned long totalSeconds = (hours * 3600UL) + (minutes * 60UL);
  if (totalSeconds > 0) {
    timerStopAt = millis() + (totalSeconds * 1000UL);
    timerActive = true;
    updateRelay(true);
  }
  server.sendHeader("Location", "/", true);
  server.send(302, "");
}

void scanNetworks() {
  Serial.println("🔎 Wi-Fi ağları taranıyor...");
  int n = WiFi.scanNetworks();
  if (n <= 0) Serial.println("⚠ Hiç ağ bulunamadı.");
  else {
    for (int i = 0; i < n; i++) Serial.printf("%d: %s (RSSI: %d)\n", i + 1, WiFi.SSID(i).c_str(), WiFi.RSSI(i));
  }
  WiFi.scanDelete();
}

bool connectSTA(unsigned long timeout = 30000) {
  WiFi.disconnect(true);
  delay(500);
  WiFi.mode(WIFI_STA);
  WiFi.setHostname("AkilliPriz");
  Serial.printf("📶 %s ağına bağlanılıyor...\n", STA_SSID);
  WiFi.begin(STA_SSID, STA_PASS);
  unsigned long start = millis();
  while (millis() - start < timeout) {
    if (WiFi.status() == WL_CONNECTED) {
      Serial.println("\n✅ Wi-Fi bağlantısı başarılı!");
      Serial.print("IP: "); Serial.println(WiFi.localIP());
      configTime(gmtOffset_sec, daylightOffset_sec, ntpServer);
      return true;
    }
    delay(500);
    Serial.print(".");
  }
  return false;
}

void startAP() {
  Serial.println("📡 STA bağlanamadı, AP açılıyor...");
  WiFi.mode(WIFI_AP);
  WiFi.softAP(AP_SSID, AP_PASS);
  Serial.print("AP IP: "); Serial.println(WiFi.softAPIP());
}

void setup() {
  Serial.begin(115200);

  EEPROM.begin(EEPROM_SIZE);
  EEPROM.get(0, totalOnDuration);

  pinMode(RELAY_PIN, OUTPUT);
  digitalWrite(RELAY_PIN, LOW);

  // I2C (Senin belirttiğin 8 ve 9 nolu pinler)
  Wire.begin(SDA_PIN, SCL_PIN);
  if (!tempsensor.begin(0x18)) {
    Serial.println("❌ MCP9808 bulunamadı!");
  }

  scanNetworks();
  if (!connectSTA()) {
    startAP();
  }

  if (!rtc.begin()) {
    Serial.println("❌ RTC bulunamadı!");
    rtcOK = false;
  } else {
    rtcOK = true;
  }

  if (rtcOK && WiFi.status() == WL_CONNECTED) {
    configTime(gmtOffset_sec, daylightOffset_sec, ntpServer);
    struct tm timeinfo;
    if (getLocalTime(&timeinfo)) {
      rtc.adjust(DateTime(timeinfo.tm_year + 1900, timeinfo.tm_mon + 1, timeinfo.tm_mday, timeinfo.tm_hour, timeinfo.tm_min, timeinfo.tm_sec));
      Serial.println("⏰ NTP → RTC senkronize edildi");
    }
  }

  server.on("/", handleRoot);
  server.on("/login", HTTP_POST, handleLogin);
  server.on("/data", handleData);
  server.on("/on", HTTP_POST, handleOn);
  server.on("/off", HTTP_POST, handleOff);
  server.on("/timer", HTTP_POST, handleTimer);
  server.on("/reset", handleReset);
  server.on("/time", []() { server.send(200, "text/plain; charset=utf-8", getDateTime()); });
  server.on("/table", handleTable);
  
  // LOG JSON
  server.on("/logs", []() {
    String json = "{\"logs\":[";
    for (int i = 0; i < 6; i++) {
      if (logs[i].tarih == "") continue;
      json += "{\"tarih\":\"" + logs[i].tarih + "\",";
      json += "\"sicaklik\":" + String(logs[i].sicaklik, 2) + ",";
      json += "\"akim\":" + String(logs[i].akim, 2) + ",";
      json += "\"gerilim\":" + String(logs[i].gerilim, 1) + ",";
      json += "\"guc\":" + String(logs[i].guc, 1) + ",";
      json += "\"sure\":" + String(logs[i].sure) + ",";
      json += "\"sicaklikRaporu\":\"" + logs[i].sicaklikRaporu + "\"},";
    }
    if (json.endsWith(",")) json.remove(json.length() - 1);
    json += "]}";
    server.send(200, "application/json", json);
  });

  server.on("/weekly", []() {
    String json = "{";
    json += "\"tarih\":\"" + haftalik[0].tarih + "\",";
    json += "\"ortSicaklik\":" + String(haftalik[0].ortSicaklik, 2) + ",";
    json += "\"ortGuc\":" + String(haftalik[0].ortGuc, 2) + ",";
    json += "\"toplamSure\":" + String(haftalik[0].toplamSure);
    json += "}";
    server.send(200, "application/json", json);
  });

  server.on("/monthly", []() {
    String json = "{";
    json += "\"tarih\":\"" + aylik[0].tarih + "\",";
    json += "\"ortSicaklik\":" + String(aylik[0].ortSicaklik, 2) + ",";
    json += "\"ortGuc\":" + String(aylik[0].ortGuc, 2) + ",";
    json += "\"toplamSure\":" + String(aylik[0].toplamSure);
    json += "}";
    server.send(200, "application/json", json);
  });

  server.begin();
  Serial.println("🌐 Web sunucusu çalışıyor.");
}

void loop() {
  server.handleClient();
  
  // Sıcaklık oku
  tempsensor.wake();
  tempC = tempsensor.readTempC();
  tempsensor.shutdown();
  
  // --- PZEM OKUMA (YENİ) ---
  readPZEM();
  // -------------------------

  DateTime now = rtc.now();
  int dateKey = now.year() * 10000 + now.month() * 100 + now.day();

  // GÜNLÜK KAYIT DÖNGÜSÜ
  if (lastDateKey != dateKey) {
    lastDateKey = dateKey;
    if (logIndex < 5) logIndex++;
    else {
      for (int i = 0; i < 5; i++) logs[i] = logs[i + 1];
      logIndex = 5;
    }
    logs[logIndex].tarih = getDateTime();
    logs[logIndex].sicaklik = tempC;
    // Artık gerçek verileri basıyoruz
    logs[logIndex].akim = liveCurrent;
    logs[logIndex].gerilim = liveVoltage;
    logs[logIndex].guc = livePower;
    logs[logIndex].sure = (totalOnDuration / 1000);
    logs[logIndex].sicaklikRaporu = (tempC > TEMP_LIMIT) ? "⚠ 30°C aşıldı — " + getDateTime() : "✅ Normal";
    Serial.println("📅 Yeni gün eklendi.");
  }

  // HAFTALIK DÖNGÜ
  int weekKey = (now.year() * 100) + (now.month() * 10) + (now.day() / 7);
  if (lastWeekKey != weekKey) {
    lastWeekKey = weekKey;
    weekSumTemp = 0; weekSumPower = 0; weekCount = 0;
    haftalik[0].ortSicaklik = 0; haftalik[0].ortGuc = 0; haftalik[0].toplamSure = 0;
    Serial.println("🔄 Yeni hafta algılandı.");
  }

  // AYLIK DÖNGÜ
  int monthNow = now.month() - 1;
  if (currentMonth != monthNow) {
    currentMonth = monthNow;
    monthSumTemp = 0; monthSumPower = 0; monthCount = 0;
    aylik[0].ortSicaklik = 0; aylik[0].ortGuc = 0; aylik[0].toplamSure = 0;
    Serial.println("🔁 Yeni ay: aylık özet sıfırlandı.");
  }

  // AŞIRI SICAKLIK KORUMASI
  if (!isnan(tempC) && tempC > TEMP_LIMIT && relayState) {
    updateRelay(false);
    Serial.println("⚠ Aşırı sıcaklık! Röle otomatik kapatıldı.");
  }

  // ZAMANLAYICI KONTROLÜ
  if (timerActive && millis() > timerStopAt) {
    timerActive = false;
    updateRelay(false);
    Serial.println("⏰ Zamanlayıcı süresi bitti.");
  }

  // LOG GÜNCELLEME (Dakikada bir)
  if (millis() - lastLog > 60000UL) {
    updateLog();
  }

  delay(100); 
}