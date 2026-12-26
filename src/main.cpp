// M5StickC Plus2 / M5StickS3, библиотека M5Unified
// Для S3 в Arduino IDE: USB CDC On Boot = Enabled
//
// Протокол (115200, одна строка, в конце \n):
// R=4K;F=60;B=85;S=Standard;Z=1.0x;M=42G;T=38C;C=1
#include <M5Unified.h>
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLE2902.h>

// Когда будет картинка: image.h с массивом
// const uint16_t myImage[100*100], затем раскомментировать две строки
#include "image.h"
#define HAS_IMAGE

M5Canvas canvas(&M5.Display);
extern volatile bool btConnected;

struct State {
  String res = "--", fps = "--", stab = "--", zoom = "--", mem = "--", temp = "--";
  int bat = -1;
  bool rec = false;
} st;

String line;
uint32_t lastRx = 0;

void parseLine(const String& in) {
  int start = 0;
  bool ok = false;
  while (start < (int)in.length()) {
    int end = in.indexOf(';', start);
    if (end < 0) end = in.length();
    if (end - start >= 3 && in[start + 1] == '=') {
      char key = in[start];
      String v = in.substring(start + 2, end);
      ok = true;
      switch (key) {
        case 'R': st.res = v; break;
        case 'F': st.fps = v; break;
        case 'B': st.bat = constrain(v.toInt(), 0, 100); break;
        case 'S': st.stab = v; break;
        case 'Z': st.zoom = v; break;
        case 'M': st.mem = v; break;
        case 'T': st.temp = v; break;
        case 'C': st.rec = v.toInt() != 0; break;
        default: ok = false;
      }
    }
    start = end + 1;
  }
  if (ok) lastRx = millis();
}

void text(int x, int y, int size, uint16_t color, const String& s) {
  canvas.setTextSize(size);
  canvas.setTextColor(color);
  canvas.setCursor(x, y);
  canvas.print(s);
}

void draw() {
  bool link = lastRx && millis() - lastRx < 3000;
  canvas.fillSprite(TFT_BLACK);

  // левая половина: картинка по центру
#ifdef HAS_IMAGE
  canvas.pushImage(10, 17, 100, 100, myImage);
#else
  canvas.drawRect(10, 17, 100, 100, TFT_DARKGREY);
  text(42, 63, 1, TFT_DARKGREY, "IMAGE");
#endif
  canvas.drawFastVLine(120, 6, 123, TFT_DARKGREY);

  const int x = 126;
  if (!link) {
    text(x, 50, 2, TFT_RED, "NO LINK");
    text(x, 74, 1, btConnected ? TFT_CYAN : TFT_DARKGREY, btConnected ? "BT connected" : "BT: M5Cam");
  } else {
    uint16_t batColor = st.bat <= 20 ? TFT_RED : TFT_GREEN;
    text(x, 4, 2, TFT_WHITE, st.res + " " + st.fps + "FPS");
    text(x, 23, 2, batColor, "BAT " + (st.bat < 0 ? String("--") : String(st.bat) + "%"));
    text(x, 42, 1, TFT_DARKGREY, "STABILIZATION");
    text(x, 52, 2, TFT_CYAN, st.stab);
    text(x, 71, 2, TFT_WHITE, "ZOOM " + st.zoom);
    text(x, 89, 2, TFT_WHITE, "FREE " + st.mem);
    text(x, 107, 2, TFT_WHITE, "TEMP " + st.temp);
    text(x, 125, 1, st.rec ? TFT_RED : TFT_DARKGREY, st.rec ? "* REC" : "STANDBY");
  }
  canvas.pushSprite(0, 0);
}

// Bluetooth LE, профиль Nordic UART
#define SVC_UUID "6E400001-B5A3-F393-E0A9-E50E24DCCA9E"
#define RX_UUID  "6E400002-B5A3-F393-E0A9-E50E24DCCA9E"  // телефон -> стик
#define TX_UUID  "6E400003-B5A3-F393-E0A9-E50E24DCCA9E"  // стик -> телефон

BLECharacteristic* tx = nullptr;
QueueHandle_t rxQueue;
volatile bool btConnected = false;
bool screenOff = false;

class ServerEvents : public BLEServerCallbacks {
  void onConnect(BLEServer*) override { btConnected = true; }
  void onDisconnect(BLEServer*) override { btConnected = false; BLEDevice::startAdvertising(); }
};

class RxEvents : public BLECharacteristicCallbacks {
  void onWrite(BLECharacteristic* c) override {
    auto v = c->getValue();
    for (size_t i = 0; i < v.length(); i++) {
      char ch = v[i];
      xQueueSend(rxQueue, &ch, 0);
    }
  }
};

void startBle() {
  rxQueue = xQueueCreate(256, sizeof(char));
  BLEDevice::init("M5Cam");
  BLEServer* server = BLEDevice::createServer();
  server->setCallbacks(new ServerEvents());
  BLEService* svc = server->createService(SVC_UUID);
  tx = svc->createCharacteristic(TX_UUID, BLECharacteristic::PROPERTY_NOTIFY);
  tx->addDescriptor(new BLE2902());
  BLECharacteristic* rx = svc->createCharacteristic(
      RX_UUID, BLECharacteristic::PROPERTY_WRITE | BLECharacteristic::PROPERTY_WRITE_NR);
  rx->setCallbacks(new RxEvents());
  svc->start();
  BLEDevice::getAdvertising()->addServiceUUID(SVC_UUID);
  BLEDevice::startAdvertising();
}

void sendCmd(const char* cmd) {
  Serial.println(cmd);
  if (btConnected) {
    String msg = String(cmd) + "\n";
    tx->setValue((uint8_t*)msg.c_str(), msg.length());
    tx->notify();
  }
}

void feed(char c) {
  static bool overflow = false;
  if (c == '\n') {
    line.trim();
    if (!overflow) parseLine(line);
    line = "";
    overflow = false;
  } else if (line.length() < 128) {
    line += c;
  } else {
    overflow = true;
  }
}

void setup() {
  auto cfg = M5.config();
  M5.begin(cfg);
  Serial.begin(115200);
  M5.Display.setRotation(1);
  canvas.createSprite(M5.Display.width(), M5.Display.height());
  canvas.setSwapBytes(true);
  canvas.setTextWrap(false);
  startBle();
}

void loop() {
  M5.update();

  char c;
  while (Serial.available()) feed(Serial.read());
  while (xQueueReceive(rxQueue, &c, 0) == pdTRUE) feed(c);

  if (screenOff) {
    if (M5.BtnA.isPressed()) {
      M5.Display.wakeup();
      M5.Display.setBrightness(127);
      screenOff = false;
      // отпускание не должно запустить запись
      while (M5.BtnA.isPressed()) { delay(10); M5.update(); }
    }
    delay(20);
    return;
  }

  // только BtnA (M5) и BtnB; кнопка питания не используется
  if (M5.BtnA.wasClicked())       sendCmd("CMD=REC");
  if (M5.BtnA.wasHold())          sendCmd("CMD=MODE");
  if (M5.BtnB.wasSingleClicked()) sendCmd("CMD=STAB");
  if (M5.BtnB.wasDoubleClicked()) sendCmd("CMD=ZOOM");
  if (M5.BtnB.pressedFor(2000)) {  // погасить экран, связь остаётся
    M5.Display.setBrightness(0);
    M5.Display.sleep();
    screenOff = true;
    return;
  }

  static uint32_t lastDraw = 0;
  if (millis() - lastDraw >= 200) {
    lastDraw = millis();
    draw();
  }
}
