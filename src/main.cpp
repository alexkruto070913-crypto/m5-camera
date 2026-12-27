#include <M5Unified.h>
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLE2902.h>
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
enum Screen { MENU, PHOTO, VIDEO, GALLERY } scr = MENU;
const char* names[] = {"PHOTO", "VIDEO", "GALLERY"};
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

void battery() {
  int b = M5.Power.getBatteryLevel();
  cv.fillRect(190, 0, 50, 14, TFT_BLACK);
  cv.drawRect(193, 3, 20, 9, TFT_WHITE);
  cv.fillRect(213, 5, 2, 5, TFT_WHITE);
  cv.fillRect(195, 5, constrain(b, 0, 100) * 16 / 100, 5, b <= 20 ? TFT_RED : TFT_GREEN);
  cv.setTextSize(1);
  cv.setTextColor(TFT_WHITE);
  cv.setCursor(218, 4);
  cv.printf("%d%%", b);
}

void label(int x, int y, int size, uint16_t color, const char* s) {
  cv.setTextSize(size); cv.setTextColor(color); cv.setCursor(x, y); cv.print(s);
}

void draw() {
  if (scr == MENU || !linked || (int)scr != shown) cv.fillSprite(TFT_BLACK);
  shown = scr;
  if (scr == MENU) {
    for (int i = 0; i < 3; i++) {
      bool on = i == sel;
      cv.fillRoundRect(30, 20 + i * 36, 180, 30, 6, on ? TFT_WHITE : 0x2104);
      label(78, 28 + i * 36, 2, on ? TFT_BLACK : TFT_WHITE, names[i]);
    }
    label(4, 4, 1, linked ? TFT_CYAN : TFT_RED, linked ? "BT OK" : "NO BT");
  } else {
    if (frameReady) cv.drawJpg(jpg, got, 0, 0, 240, 135, 0, 0, 1.5f, 1.5f);
    else if (!linked) label(72, 60, 2, TFT_RED, "NO LINK");
    cv.fillRect(0, 0, 70, 14, TFT_BLACK);
    label(4, 4, 1, TFT_WHITE, names[scr - 1]);
    cv.fillRect(0, 119, 240, 16, TFT_BLACK);
    char s[48];
    if (scr == GALLERY) snprintf(s, sizeof(s), "%s", info);
    else snprintf(s, sizeof(s), "%sp  MIC %s", q, mic ? "ON" : "OFF");
    label(4, 123, 1, TFT_WHITE, s);
    if (rec) {
      cv.fillCircle(180, 127, 4, TFT_RED);
      snprintf(s, sizeof(s), "%02d:%02d", secs / 60, secs % 60);
      label(190, 123, 1, TFT_RED, s);
    }
  }
  battery();
  cv.pushSprite(0, 0);
}

void go(Screen s) {
  scr = s; frameReady = false; need = 0; dirty = true;
  send("M:" + String((int)s));
}

void setup() {
  auto cfg = M5.config();
  M5.begin(cfg);
  M5.Display.setRotation(1);
  cv.createSprite(240, 135);
  cv.setTextWrap(false);
  cv.setSwapBytes(true);

  cv.fillSprite(TFT_BLACK);
  cv.pushImage(70, 18, 100, 100, myImage);   // заставка
  battery();
  cv.pushSprite(0, 0);
  delay(2500);

  BLEDevice::init("M5Cam");
  BLEDevice::setMTU(247);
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
      M5.Display.wakeup(); M5.Display.setBrightness(127); off = false; dirty = true;
      while (M5.BtnA.isPressed()) { delay(10); M5.update(); }
    }
    delay(20);
    return;
  }
  if (M5.BtnB.pressedFor(2000)) { M5.Display.setBrightness(0); M5.Display.sleep(); off = true; return; }

  if (scr == MENU) {
    if (M5.BtnB.wasSingleClicked()) { sel = (sel + 1) % 3; dirty = true; }
    if (M5.BtnA.wasClicked()) go((Screen)(sel + 1));
  } else {
    if (M5.BtnA.wasHold()) go(MENU);
    else if (M5.BtnA.wasClicked()) send("SHOT");
    if (M5.BtnB.wasSingleClicked()) send(scr == GALLERY ? "NEXT" : "Q");
    if (M5.BtnB.wasDoubleClicked()) send("MIC");
  }

  static uint32_t last = 0;
  bool newFrame = frameReady && scr != MENU;
  if (dirty || newFrame || millis() - last > 5000) {
    dirty = false; last = millis();
    draw();
    if (newFrame) send("OK");      // готов принять следующий кадр
    frameReady = false;
  }
}

