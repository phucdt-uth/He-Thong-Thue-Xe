#include <Arduino.h>
#include <WiFi.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>
#include <ctype.h>
#include <string.h>
#include <stdlib.h>
#include <stdint.h>

// ======================================
// 1. CAU HINH CHAN GPIO (THEO DIAGRAM.JSON)
// ======================================
#define LED_GREEN   25   // led3: limegreen -> esp:25 (Tin hieu manh)
#define LED_YELLOW  26   // led2: yellow    -> esp:26 (Tin hieu trung binh)
#define LED_RED     27   // led1: red       -> esp:27 (Tin hieu yeu / Mat song)
#define BUZZER      23   // bz1:2           -> esp:23 (Coi canh bao)
#define POT_PIN     34   // pot1:SIG        -> esp:34 (Bien tro test du phong)
#define SDA_PIN     21   // lcd1:SDA        -> esp:21
#define SCL_PIN     22   // lcd1:SCL        -> esp:22

// ======================================
// 2. CAU HINH WIFI DIEN THOAI & MQTT
// ======================================
LiquidCrystal_I2C lcd(0x27, 16, 2);
WiFiClient espClient;
PubSubClient mqttClient(espClient);

// THAY THONG TIN DIEM PHAT WIFI (2.4GHz) TREN DIEN THOAI CUA BAN VAO DAY:
const char* WIFI_SSID = "Wokwi-GUEST";
const char* WIFI_PASS = "";
const char* MA_XE     = "XE_01";

const char* MQTT_BROKER  = "broker.emqx.io";
const int   MQTT_PORT    = 1883;
const char* TOPIC_STATUS = "phucdt/iot/xe_01/status";
const char* TOPIC_CMD    = "phucdt/iot/xe_01/cmd";

// true: 1 giay = 1 phut thue (de test nhanh)
// false: 1 giay = 1 giay thue (thoi gian thuc)
const bool CHE_DO_DEMO = true;

const unsigned long CHU_KY_MS        = 1000UL;
const unsigned long LCD_REFRESH_MS   = 500UL;
const unsigned long RSSI_REFRESH_MS  = 300UL;
const unsigned long WIFI_RETRY_MS    = 8000UL;
const unsigned long MQTT_RETRY_MS    = 5000UL;
const unsigned long CLOUD_PUSH_MS    = 1200UL;
const unsigned long CANH_BAO_SONG_MS = 5000UL;

// ======================================
// 3. TRANG THAI THUE XE & BIEN TOAN CUC
// ======================================
enum TrangThaiThue {
  SAN_SANG = 0,
  DANG_THUE = 1,
  QUA_HAN = 2
};

TrangThaiThue trangThai = SAN_SANG;

long soTienThue = 0;
uint32_t giayConLai = 0;

// Che do nguon RSSI:
// 0 = WiFi that dien thoai | 1 = Bien tro phan cung | 2 = Thanh keo Web Dashboard
int nguonRSSI = 0;
int rssiWeb = -55;

bool giaLapMatSong = false;
bool dangMatSong = false;
bool wifiTruoc = false;
bool buzzerBat = false;
bool guiNgayLapTuc = true;

int rssi = -100;
int mucTinHieu = 0;
int tanSoBuzzer = 0;

unsigned long mocDem = 0;
unsigned long mocMatSong = 0;
unsigned long mocWiFi = 0;
unsigned long mocMQTT = 0;
unsigned long mocRSSI = 0;
unsigned long lastLCD = 0;
unsigned long mocGuiCloud = 0;

char boDemNhap[24];
int viTriNhap = 0;
bool nhapQuaDai = false;

// ======================================
// 4. BANG GIA & TIEN ICH PHAN CUNG
// ======================================
int quyDoiThoiGian(long soTien) {
  switch (soTien) {
    case 5000:  return 30;
    case 10000: return 60;
    case 15000: return 90;
    case 20000: return 120;
    default:    return -1;
  }
}

void allLedOff() {
  digitalWrite(LED_GREEN, LOW);
  digitalWrite(LED_YELLOW, LOW);
  digitalWrite(LED_RED, LOW);
}

void stopBuzzer() {
  noTone(BUZZER);
  buzzerBat = false;
  tanSoBuzzer = 0;
}

bool wifiThucOK() {
  return WiFi.status() == WL_CONNECTED;
}

bool xeTrongVung() {
  return wifiThucOK() && !giaLapMatSong;
}

bool matSongQua5Giay(unsigned long now) {
  return dangMatSong && (now - mocMatSong >= CANH_BAO_SONG_MS);
}

int maCanhBao(unsigned long now) {
  return (trangThai == QUA_HAN ? 2 : 0) | (matSongQua5Giay(now) ? 1 : 0);
}

// ======================================
// 5. HAM HIEN THI LCD 16x2
// ======================================
void inDongLCD(int hang, const char* noiDung) {
  lcd.setCursor(0, hang);
  int doDai = strlen(noiDung);
  if (doDai > 16) doDai = 16;

  for (int i = 0; i < doDai; i++) {
    lcd.print(noiDung[i]);
  }
  for (int i = doDai; i < 16; i++) {
    lcd.print(' ');
  }
}

void hienThiSanSang() {
  char dong1[17], dong2[17];
  snprintf(dong1, sizeof(dong1), "%s: SAN SANG", MA_XE);
  snprintf(dong2, sizeof(dong2), "TIEN:0 %s", xeTrongVung() ? "WiFi:OK" : "NO-WIFI");
  inDongLCD(0, dong1);
  inDongLCD(1, dong2);
}

void hienThiThoiGian() {
  unsigned long gio = giayConLai / 3600UL;
  unsigned long phut = (giayConLai % 3600UL) / 60UL;
  unsigned long giay = giayConLai % 60UL;

  char dong[17];
  snprintf(dong, sizeof(dong), "%02lu:%02lu:%02lu %s",
           gio, phut, giay, xeTrongVung() ? "WiFi:OK" : "LOST");
  inDongLCD(1, dong);
}

void hienThiDangThue() {
  char dong[17];
  snprintf(dong, sizeof(dong), "%s %ld VND", MA_XE, soTienThue);
  inDongLCD(0, dong);
  hienThiThoiGian();
}

void hienThiQuaHan() {
  char dong1[17], dong2[17];
  snprintf(dong1, sizeof(dong1), "%s: QUA HAN", MA_XE);
  snprintf(dong2, sizeof(dong2), "TRA XE! %s", xeTrongVung() ? "WiFi:OK" : "LOST");
  inDongLCD(0, dong1);
  inDongLCD(1, dong2);
}

void capNhatLCD() {
  if (trangThai == SAN_SANG) hienThiSanSang();
  else if (trangThai == DANG_THUE) hienThiDangThue();
  else hienThiQuaHan();
}

// ======================================
// 6. XUAT THOI GIAN & KIEM TRA TRANG THAI
// ======================================
void inThoiGianSerial() {
  unsigned long gio = giayConLai / 3600UL;
  unsigned long phut = (giayConLai % 3600UL) / 60UL;
  unsigned long giay = giayConLai % 60UL;
  Serial.printf("CON LAI: %02lu:%02lu:%02lu\n", gio, phut, giay);
}

void kiemTraTrangThai() {
  Serial.println("------------------------");
  Serial.printf("MA XE: %s | TRANG THAI: %d | TIEN: %ld\n", MA_XE, (int)trangThai, soTienThue);
  if (trangThai == DANG_THUE) inThoiGianSerial();
  Serial.printf("WIFI: %s | NGUON RSSI: %d (%d dBm) | DASHBOARD: %s\n",
                xeTrongVung() ? "TRONG VUNG" : "MAT SONG",
                nguonRSSI, rssi,
                mqttClient.connected() ? "ONLINE" : "OFFLINE");
  Serial.println("------------------------");
}

// ======================================
// 7. NGHIEP VU THUE XE & TRA XE
// ======================================
void batDauThue(long soTien, int soPhut) {
  if (trangThai != SAN_SANG) {
    Serial.println("LOI: XE CHUA SAN SANG!");
    return;
  }

  soTienThue = soTien;
  giayConLai = (uint32_t)soPhut * 60UL;
  trangThai = DANG_THUE;
  mocDem = millis();
  guiNgayLapTuc = true;

  hienThiDangThue();
  Serial.printf("BAT DAU THUE: %ld VND (%d PHUT)\n", soTienThue, soPhut);
}

void xacNhanTraXe() {
  if (trangThai == SAN_SANG) {
    Serial.println("XE DA SAN SANG!");
    return;
  }

  Serial.printf("XAC NHAN TRA XE THANH CONG (TIEN: %ld VND)\n", soTienThue);
  soTienThue = 0;
  giayConLai = 0;
  trangThai = SAN_SANG;
  mocDem = millis();
  guiNgayLapTuc = true;

  hienThiSanSang();
}

void doiGiaLapMatSong(bool mat) {
  if (giaLapMatSong == mat) return;
  giaLapMatSong = mat;
  guiNgayLapTuc = true;
  Serial.println(mat ? "DEMO: NGAT KET NOI VUNG WIFI!" : "DEMO: KHOI PHUC VUNG WIFI.");
}

// ======================================
// 8. GIAO TIEP MQTT VOI WEB DASHBOARD
// ======================================
void guiDuLieuDashboard(unsigned long now) {
  if (!mqttClient.connected()) return;
  if (!guiNgayLapTuc && (now - mocGuiCloud < CLOUD_PUSH_MS)) return;

  mocGuiCloud = now;
  guiNgayLapTuc = false;

  JsonDocument doc;
  doc["maXe"]      = MA_XE;
  doc["trangThai"] = (int)trangThai;
  doc["tien"]      = soTienThue;
  doc["giay"]      = giayConLai;
  doc["rssi"]      = rssi;
  doc["muc"]       = mucTinHieu;
  doc["vung"]      = xeTrongVung() ? 1 : 0;
  doc["canhBao"]   = maCanhBao(now);
  doc["giaLap"]    = giaLapMatSong ? 1 : 0;
  doc["nguonRSSI"] = nguonRSSI;
  doc["demo"]      = CHE_DO_DEMO ? 1 : 0;

  char buffer[280];
  serializeJson(doc, buffer);
  mqttClient.publish(TOPIC_STATUS, buffer, true);
}

void nhanLenhMQTT(char* topic, byte* payload, unsigned int length) {
  JsonDocument doc;
  if (deserializeJson(doc, payload, length)) return;

  const char* action = doc["action"] | "";
  long value = doc["value"] | 0;

  Serial.printf("[WEB DASHBOARD] Lenh: %s | Gia tri: %ld\n", action, value);

  if (strcmp(action, "THUE") == 0) {
    int soPhut = quyDoiThoiGian(value);
    if (soPhut > 0) batDauThue(value, soPhut);
  }
  else if (strcmp(action, "TRA") == 0) {
    xacNhanTraXe();
  }
  else if (strcmp(action, "SIM_LOST") == 0) {
    doiGiaLapMatSong(value != 0);
  }
  else if (strcmp(action, "SET_RSSI_MODE") == 0) {
    // 0: WiFi that, 1: Bien tro, 2: Web Slider
    if (value >= 0 && value <= 2) {
      nguonRSSI = (int)value;
      guiNgayLapTuc = true;
      Serial.printf("DEMO: Chuyen nguon RSSI sang che do %d\n", nguonRSSI);
    }
  }
  else if (strcmp(action, "SET_RSSI_VAL") == 0) {
    nguonRSSI = 2; // Tu dong chuyen sang che do Web Slider khi keo thanh truot
    rssiWeb = constrain((int)value, -100, -30);
    guiNgayLapTuc = true;
  }
  else if (strcmp(action, "SYNC") == 0) {
    guiNgayLapTuc = true;
  }
}

void duyTriMQTT(unsigned long now) {
  if (!wifiThucOK()) return;

  if (mqttClient.connected()) {
    mqttClient.loop();
    return;
  }

  if (now - mocMQTT >= MQTT_RETRY_MS) {
    mocMQTT = now;
    String clientId = "esp32_xe01_" + String(random(0xffff), HEX);
    if (mqttClient.connect(clientId.c_str())) {
      Serial.println("DASHBOARD: Da ket noi Web Dashboard thanh cong!");
      mqttClient.subscribe(TOPIC_CMD);
      guiNgayLapTuc = true;
    }
  }
}

// ======================================
// 9. HUONG DAN & XU LY LENH SERIAL
// ======================================
void huongDan() {
  Serial.println("===== DANH SACH LENH =====");
  Serial.println("5000 / 10000 / 15000 / 20000 : Thue xe");
  Serial.println("TRA : Tra xe | TT : Trang thai | HELP : Huong dan");
  Serial.println("D / R : Gia lap mat song / Khoi phuc song");
  Serial.println("M : Doi nguon RSSI (WiFi that / Bien tro / Web)");
  Serial.println("==========================");
}

void xuLyLenh(char* lenh) {
  for (int i = 0; lenh[i] != '\0'; i++) {
    lenh[i] = toupper((unsigned char)lenh[i]);
  }
  if (strlen(lenh) == 0) return;

  if (strcmp(lenh, "TRA") == 0) { xacNhanTraXe(); return; }
  if (strcmp(lenh, "TT") == 0)  { kiemTraTrangThai(); return; }
  if (strcmp(lenh, "HELP") == 0){ huongDan(); return; }
  if (strcmp(lenh, "D") == 0)   { doiGiaLapMatSong(true); return; }
  if (strcmp(lenh, "R") == 0)   { doiGiaLapMatSong(false); return; }
  if (strcmp(lenh, "M") == 0)   {
    nguonRSSI = (nguonRSSI + 1) % 3;
    guiNgayLapTuc = true;
    Serial.printf("NGUON RSSI: %d (0=WiFi, 1=Bien tro, 2=Web)\n", nguonRSSI);
    return;
  }

  for (int i = 0; lenh[i] != '\0'; i++) {
    if (lenh[i] < '0' || lenh[i] > '9') {
      Serial.println("LOI: LENH KHONG HOP LE!");
      return;
    }
  }

  long soTien = atol(lenh);
  int soPhut = quyDoiThoiGian(soTien);
  if (soPhut == -1) {
    Serial.println("LOI: SO TIEN KHONG HOP LE!");
    return;
  }

  batDauThue(soTien, soPhut);
}

void docSerial() {
  while (Serial.available() > 0) {
    char kyTu = Serial.read();
    if (kyTu == '\r') continue;

    if (kyTu == '\n') {
      if (nhapQuaDai) {
        Serial.println("LOI: LENH QUA DAI!");
      } else {
        boDemNhap[viTriNhap] = '\0';
        xuLyLenh(boDemNhap);
      }
      viTriNhap = 0;
      nhapQuaDai = false;
    } else {
      if (viTriNhap < (int)sizeof(boDemNhap) - 1) {
        if (!nhapQuaDai) boDemNhap[viTriNhap++] = kyTu;
      } else {
        nhapQuaDai = true;
      }
    }
  }
}

// ======================================
// 10. CAP NHAT TIMER, WIFI DIEN THOAI, RSSI & BUZZER
// ======================================
void capNhatDemNguoc(unsigned long now) {
  if (trangThai != DANG_THUE) return;

  unsigned long soChuKy = (now - mocDem) / CHU_KY_MS;
  if (soChuKy == 0) return;

  mocDem += soChuKy * CHU_KY_MS;
  unsigned long giayMoiChuKy = CHE_DO_DEMO ? 60UL : 1UL;
  unsigned long chuKyDenHan = (giayConLai + giayMoiChuKy - 1UL) / giayMoiChuKy;

  if (soChuKy >= chuKyDenHan) {
    giayConLai = 0;
    trangThai = QUA_HAN;
    guiNgayLapTuc = true;
    hienThiQuaHan();
    Serial.println("THOI GIAN THUE DA HET -> QUA HAN!");
    return;
  }

  giayConLai -= soChuKy * giayMoiChuKy;
  if (CHE_DO_DEMO || giayConLai % 10 == 0) {
    inThoiGianSerial();
  }
}

void connectWiFi() {
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  mocWiFi = millis();
  Serial.printf("WIFI: Dang ket noi toi '%s'...\n", WIFI_SSID);
}

void capNhatWiFi(unsigned long now) {
  bool online = wifiThucOK();
  if (online != wifiTruoc) {
    wifiTruoc = online;
    if (online) {
      Serial.printf("WIFI: DA KET NOI! IP: %s\n", WiFi.localIP().toString().c_str());
      guiNgayLapTuc = true;
    } else {
      Serial.println("WIFI: MAT KET NOI VOI DIEN THOAI!");
    }
  }

  if (!online && now - mocWiFi >= WIFI_RETRY_MS) {
    mocWiFi = now;
    WiFi.disconnect();
    WiFi.begin(WIFI_SSID, WIFI_PASS);
  }

  bool mat = !xeTrongVung();
  if (mat && !dangMatSong) {
    dangMatSong = true;
    mocMatSong = now;
    guiNgayLapTuc = true;
    Serial.println("CANH BAO: XE RA NGOAI VUNG PHU SONG!");
  } else if (!mat && dangMatSong) {
    dangMatSong = false;
    guiNgayLapTuc = true;
    Serial.println("THONG BAO: XE DA VAO LAI VUNG PHU SONG.");
  }
}

void capNhatRSSI(unsigned long now) {
  if (!xeTrongVung()) {
    rssi = -100;
    mucTinHieu = 0;
    allLedOff();
    digitalWrite(LED_RED, (now / 400UL) % 2UL ? HIGH : LOW);
    return;
  }

  if (now - mocRSSI < RSSI_REFRESH_MS) return;
  mocRSSI = now;

  if (nguonRSSI == 1) {
    rssi = (int)map(analogRead(POT_PIN), 0, 4095, -100, -30);
  } else if (nguonRSSI == 2) {
    rssi = rssiWeb;
  } else {
    rssi = WiFi.RSSI();
  }

  allLedOff();
  if (rssi >= -60) {
    mucTinHieu = 3;
    digitalWrite(LED_GREEN, HIGH);
  } else if (rssi >= -75) {
    mucTinHieu = 2;
    digitalWrite(LED_YELLOW, HIGH);
  } else {
    mucTinHieu = 1;
    digitalWrite(LED_RED, HIGH);
  }
}

void capNhatBuzzer(unsigned long now) {
  bool quaHan = (trangThai == QUA_HAN);
  bool matSong = matSongQua5Giay(now);

  int tanSo = quaHan ? 1000 : (matSong ? 2000 : 0);
  unsigned long chuKy = quaHan ? 800UL : 600UL;
  unsigned long batTrong = quaHan ? 500UL : 250UL;
  bool canKeu = (tanSo != 0) && (now % chuKy < batTrong);

  if (canKeu && (!buzzerBat || tanSoBuzzer != tanSo)) {
    tone(BUZZER, tanSo);
    buzzerBat = true;
    tanSoBuzzer = tanSo;
  } else if (!canKeu && buzzerBat) {
    stopBuzzer();
  }
}

// ======================================
// 11. SETUP & LOOP
// ======================================
void setup() {
  Serial.begin(115200);

  pinMode(LED_GREEN, OUTPUT);
  pinMode(LED_YELLOW, OUTPUT);
  pinMode(LED_RED, OUTPUT);
  pinMode(BUZZER, OUTPUT);
  pinMode(POT_PIN, INPUT);
  allLedOff();
  stopBuzzer();
  analogReadResolution(12);

  Wire.begin(SDA_PIN, SCL_PIN);
  lcd.init();
  lcd.backlight();
  lcd.clear();
  capNhatLCD();

  mocDem = millis();
  Serial.printf("=== HE THONG QUAN LY XE %s ===\n", MA_XE);
  huongDan();

  mqttClient.setServer(MQTT_BROKER, MQTT_PORT);
  mqttClient.setCallback(nhanLenhMQTT);
  connectWiFi();
}

void loop() {
  unsigned long now = millis();
  docSerial();
  capNhatDemNguoc(now);
  capNhatWiFi(now);
  capNhatRSSI(now);
  capNhatBuzzer(now);
  duyTriMQTT(now);
  guiDuLieuDashboard(now);

  if (now - lastLCD >= LCD_REFRESH_MS) {
    lastLCD = now;
    capNhatLCD();
  }
}