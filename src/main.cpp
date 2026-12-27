#include <M5Unified.h>
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLE2902.h>
#include <Preferences.h>
#include "image.h"
#define SVC_UUID "6E400001-B5A3-F393-E0A9-E50E24DCCA9E"
#define RX_UUID  "6E400002-B5A3-F393-E0A9-E50E24DCCA9E"
#define TX_UUID  "6E400003-B5A3-F393-E0A9-E50E24DCCA9E"

M5Canvas cv(&M5.Display);
BLECharacteristic* tx;
volatile bool linked = false, frameReady = false, dirty = true;
static uint8_t jpg[9000];
volatile size_t need = 0, got = 0;
char q[8] = "1080", info[24] = "-";
volatile int mic = 1, rec = 0, secs = 0;
enum Screen { MENU, PHOTO, VIDEO, GALLERY, SETTINGS } scr = MENU;
const char* names[] = {"PHOTO", "VIDEO", "GALLERY", "SETTINGS"};
const char* videoModes[] = {"4K 30FPS", "4K 60FPS", "1080P 30FPS", "1080P 60FPS"};
const char* quals[] = {"LOW", "MED", "HIGH"};
const int jpegQ[] = {30, 45, 65};
const char* themes[] = {"WHITE", "YELLOW", "CYAN", "RED", "BLACK"};
const uint16_t colors[] = {TFT_WHITE, TFT_YELLOW, TFT_CYAN, TFT_RED, TFT_BLACK};
const int lights[] = {30, 70, 160};
uint32_t act = 0, ackAt = 0;
int vm = 0, ql = 1, th = 0, br = 1, row = 0;
Preferences prefs;
void dots(int n, int cur);

// уровни MIN / MED / MAX
const char* levels[] = {"MIN", "MED", "MAX"};
const int cpuMhz[] = {80, 160, 240};
const esp_power_level_t btPower[] = {ESP_PWR_LVL_N12, ESP_PWR_LVL_N0, ESP_PWR_LVL_P9};
const int frameGap[] = {400, 150, 40};
const uint32_t sleepMs[] = {30000, 60000, 180000};
int bt = 1, cpu = 0, fps = 1, sl = 1, an = 1;
bool anim = false;
const int SETS = 9;
const char* setNames[] = {"VIDEO LABEL", "QUALITY", "UI COLOR", "LIGHT", "BT POWER",
                          "CPU SPEED", "FRAME RATE", "SCREEN OFF", "ANIMATION"};
const char* keys[] = {"vm", "ql", "th", "br", "bt", "cpu", "fps", "sl", "an"};
int* vals[] = {&vm, &ql, &th, &br, &bt, &cpu, &fps, &sl, &an};
const int counts[] = {4, 3, 5, 3, 3, 3, 3, 3, 2};

const char* valueText(int i) {
  static const char* times[] = {"30 SEC", "1 MIN", "3 MIN"};
  if (i == 0) return videoModes[vm];
  if (i == 2) return themes[th];
  if (i == 7) return times[sl];
  if (i == 8) return an ? "ON" : "OFF";
  return levels[*vals[i]];
}

void apply() {
  setCpuFrequencyMhz(cpuMhz[cpu]);
  M5.Display.setBrightness(lights[br]);
  BLEDevice::setPower(btPower[bt]);
}
int sel = 0, shown = 0;
bool off = false;

class Srv : public BLEServerCallbacks {
  void onConnect(BLEServer*) override { linked = true; dirty = true; }
  void onDisconnect(BLEServer*) override { linked = false; need = 0; dirty = true; BLEDevice::startAdvertising(); }
};

class Rx : public BLECharacteristicCallbacks {
  void onWrite(BLECharacteristic* c) override {
    uint8_t* d = c->getData();
    size_t n = c->getLength();
    if (n < 1) return;
    if (d[0] == 'F' && n == 3 && !frameReady) {          // начало кадра
      need = d[1] | (d[2] << 8); got = 0;
      if (need > sizeof(jpg)) need = 0;
    } else if (d[0] == 'D' && need && !frameReady) {     // кусок кадра
      if (got + n - 1 > need) { need = 0; return; }
      memcpy(jpg + got, d + 1, n - 1);
      got += n - 1;
      if (got == need) frameReady = true;
    } else if (d[0] == 'S' || d[0] == 'L') {             // статус / галерея
      char s[40] = {0};
      memcpy(s, d + 1, n - 1 < 39 ? n - 1 : 39);
      if (d[0] == 'L') strlcpy(info, s, sizeof(info));
      else {
        int m, r, t;
        if (sscanf(s, "%7[^;];%d;%d;%d", q, &m, &r, &t) == 4) { mic = m; rec = r; secs = t; }
      }
      dirty = true;
    }
  }
};

void send(const String& s) {
  if (!linked) return;
  tx->setValue((uint8_t*)s.c_str(), s.length());
  tx->notify();
}

// тема BLACK: чёрные элементы на белом фоне
uint16_t bg() { return th == 4 ? TFT_WHITE : TFT_BLACK; }
uint16_t fg() { return th == 4 ? TFT_BLACK : TFT_WHITE; }

void battery() {
  int b = M5.Power.getBatteryLevel();
  cv.fillRect(190, 0, 50, 14, bg());
  cv.drawRect(193, 3, 20, 9, fg());
  cv.fillRect(213, 5, 2, 5, fg());
  cv.fillRect(195, 5, constrain(b, 0, 100) * 16 / 100, 5, b <= 20 ? TFT_RED : TFT_GREEN);
  cv.setTextSize(1);
  cv.setTextColor(fg());
  cv.setCursor(218, 4);
  cv.printf("%d%%", b);
}

void label(int x, int y, int size, uint16_t color, const char* s) {
  cv.setTextSize(size); cv.setTextColor(color); cv.setCursor(x, y); cv.print(s);
}

bool live() { return scr == PHOTO || scr == VIDEO || scr == GALLERY; }

void list(const char* const* items, int n, int cur) {
  for (int i = 0; i < n; i++) {
    bool on = i == cur;
    cv.fillRoundRect(20, 17 + i * 29, 200, 26, 6, on ? colors[th] : 0x2104);
    label(30, 23 + i * 29, 2, on ? TFT_BLACK : TFT_WHITE, items[i]);
  }
}

// слайд меню: точки сверху, значок и название
void slide() {
  dots(4, sel);
  uint16_t c = colors[th];
  if (sel == 0) {                       // фотоаппарат
    cv.drawRoundRect(88, 38, 64, 44, 6, c);
    cv.fillRect(104, 32, 24, 7, c);
    cv.drawCircle(120, 60, 14, c);
    cv.fillCircle(120, 60, 7, c);
  } else if (sel == 1) {                // видеокамера
    cv.drawRoundRect(84, 40, 52, 40, 6, c);
    cv.fillTriangle(138, 60, 158, 44, 158, 76, c);
    cv.fillCircle(98, 52, 5, TFT_RED);
  } else if (sel == 2) {                // галерея
    cv.drawRect(96, 30, 60, 42, c);
    cv.drawRect(86, 40, 60, 42, c);
    cv.fillTriangle(92, 78, 110, 54, 128, 78, c);
    cv.fillCircle(132, 50, 5, c);
  } else {                              // настройки
    for (int i = 0; i < 3; i++) {
      cv.drawFastHLine(90, 42 + i * 17, 60, c);
      cv.fillCircle(104 + (i * 23) % 40, 42 + i * 17, 5, c);
    }
  }
  int w = strlen(names[sel]) * 18;
  label((240 - w) / 2, 98, 3, fg(), names[sel]);
}

void dots(int n, int cur) {
  int x = 120 - (n - 1) * 6;
  for (int i = 0; i < n; i++)
    cv.fillCircle(x + i * 12, 8, i == cur ? 4 : 2, i == cur ? colors[th] : TFT_DARKGREY);
}

void centered(int y, int size, uint16_t color, const char* t) {
  label((240 - (int)strlen(t) * 6 * size) / 2, y, size, color, t);
}

void screenOff() {
  M5.Display.setBrightness(0);
  M5.Display.sleep();
  off = true;
}

void draw() {
  if (!live() || !linked || (int)scr != shown) cv.fillSprite(bg());
  shown = scr;
  if (scr == MENU) {
    slide();
    label(4, 4, 1, linked ? TFT_CYAN : TFT_RED, linked ? "BT OK" : "NO BT");
  } else if (scr == SETTINGS) {
    dots(SETS, row);
    centered(34, 2, colors[th], setNames[row]);
    const char* v = valueText(row);
    centered(68, strlen(v) > 7 ? 2 : 4, fg(), v);
    centered(118, 1, TFT_DARKGREY, "M5: CHANGE   HOLD: BACK");
  } else {
    if (frameReady) cv.drawJpg(jpg, got, 0, 0, 240, 135, 0, 0, 1.5f, 1.5f);
    else if (!linked) label(72, 60, 2, TFT_RED, "NO LINK");
    cv.fillRect(0, 0, 80, 14, bg());
    if (scr != GALLERY && (millis() / 600) % 2 == 0) cv.fillCircle(7, 7, 4, TFT_RED);
    label(16, 4, 1, colors[th], names[scr - 1]);
    if (scr != PHOTO) {
      cv.fillRect(0, 119, 240, 16, bg());
      label(4, 123, 1, colors[th], scr == VIDEO ? videoModes[vm] : info);
    }
    if (rec && scr == VIDEO) {
      char s[16];
      snprintf(s, sizeof(s), "REC %02d:%02d", secs / 60, secs % 60);
      label(170, 123, 1, TFT_RED, s);
    }
  }
  battery();
  if (anim && an)                       // новый слайд выезжает справа
    for (int x = 200; x > 0; x -= 40) { cv.pushSprite(x, 0); delay(12); }
  anim = false;
  cv.pushSprite(0, 0);
}

void go(Screen s) {
  scr = s; frameReady = false; need = 0; rec = 0; dirty = true;
  send("M:" + String(s == SETTINGS ? 0 : (int)s));
  delay(30);
  send("J:" + String(jpegQ[ql]));
}

void change() {
  *vals[row] = (*vals[row] + 1) % counts[row];
  prefs.putInt(keys[row], *vals[row]);
  apply();
  dirty = true;
}

void setup() {
  auto cfg = M5.config();
  cfg.internal_imu = false;   // лишнее выключено ради батареи
  cfg.internal_mic = false;
  cfg.internal_spk = false;
  M5.begin(cfg);
  setCpuFrequencyMhz(80);
  M5.Display.setRotation(1);
  cv.createSprite(240, 135);
  cv.setTextWrap(false);
  cv.setSwapBytes(true);
  prefs.begin("m5cam");
  for (int i = 0; i < SETS; i++)
    *vals[i] = constrain((int)prefs.getInt(keys[i], *vals[i]), 0, counts[i] - 1);
  setCpuFrequencyMhz(cpuMhz[cpu]);
  M5.Display.setBrightness(lights[br]);

  cv.fillSprite(bg());
  cv.pushImage(70, 18, 100, 100, myImage);   // заставка
  battery();
  cv.pushSprite(0, 0);
  delay(2500);

  BLEDevice::init("M5Cam");
  BLEDevice::setMTU(247);
  apply();
  BLEServer* server = BLEDevice::createServer();
  server->setCallbacks(new Srv());
  BLEService* svc = server->createService(SVC_UUID);
  tx = svc->createCharacteristic(TX_UUID, BLECharacteristic::PROPERTY_NOTIFY);
  tx->addDescriptor(new BLE2902());
  svc->createCharacteristic(RX_UUID, BLECharacteristic::PROPERTY_WRITE | BLECharacteristic::PROPERTY_WRITE_NR)
     ->setCallbacks(new Rx());
  svc->start();
  BLEDevice::getAdvertising()->addServiceUUID(SVC_UUID);
  BLEDevice::startAdvertising();
}

void loop() {
  M5.update();
  if (off) {
    if (M5.BtnA.isPressed()) {
      M5.Display.wakeup(); M5.Display.setBrightness(lights[br]); off = false; dirty = true; act = millis();
      while (M5.BtnA.isPressed()) { delay(10); M5.update(); }
    }
    delay(50);
    return;
  }
  if (M5.BtnB.pressedFor(2000)) { screenOff(); return; }

  // 20 с без кнопок: экран тусклее, 60 с в меню или без связи: гаснет
  if (M5.BtnA.isPressed() || M5.BtnB.isPressed()) act = millis();
  uint32_t idle = millis() - act;
  if (idle > sleepMs[sl] && (scr == MENU || scr == SETTINGS || !linked)) { screenOff(); return; }
  int level = idle > 20000 ? 15 : lights[br];
  if (M5.Display.getBrightness() != level) M5.Display.setBrightness(level);

  if (scr == MENU) {
    if (M5.BtnB.wasSingleClicked()) { sel = (sel + 1) % 4; anim = true; dirty = true; }
    if (M5.BtnA.wasClicked()) go((Screen)(sel + 1));
  } else if (M5.BtnA.wasHold()) {
    go(MENU);
  } else if (scr == SETTINGS) {
    if (M5.BtnB.wasSingleClicked()) { row = (row + 1) % SETS; anim = true; dirty = true; }
    if (M5.BtnA.wasClicked()) change();
  } else {
    if (M5.BtnA.wasClicked() && scr != GALLERY) send("SHOT");
    if (M5.BtnB.wasSingleClicked() && scr == GALLERY) send("NEXT");
  }

  static uint32_t last = 0;
  bool newFrame = frameReady && live();
  uint32_t period = (scr == PHOTO || scr == VIDEO) ? 600 : 10000;
  if (dirty || newFrame || millis() - last >= period) {
    dirty = false; last = millis();
    draw();
    if (newFrame) ackAt = millis() + frameGap[fps];   // не чаще нескольких кадров в секунду
    frameReady = false;
  }
  if (ackAt && (int32_t)(millis() - ackAt) >= 0) { ackAt = 0; send("OK"); }
  delay(15);
}
