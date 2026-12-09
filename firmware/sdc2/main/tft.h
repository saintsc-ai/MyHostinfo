// SDC2(JUZIPi SD PRO, ESP32-C2) 화면: ST7789 240x240, SPI 모드 3, CS 없음.
// 핀 SCLK 1 · MOSI 2 · DC 0 · RST 3 · 백라이트 GPIO5(LOW 일 때 켜짐) — sdc2-desk-clock 이 실물로 확인(docs/DEVICE-FACTS.md).
// Adafruit_GFX 를 그대로 쓰고 픽셀 쓰기만 esp_lcd(SPI DMA)로 바꾼다. 프레임 버퍼 없음(이 칩 램이 화면 한 장보다 작다).
#pragma once
#include "Adafruit_GFX.h"

#define ST77XX_BLACK 0x0000
#define ST77XX_WHITE 0xFFFF
#define ST77XX_RED 0xF800
#define ST77XX_CYAN 0x07FF

class Tft : public Adafruit_GFX {
 public:
  Tft() : Adafruit_GFX(240, 240) {}
  bool begin();                                   // 버스·화면 초기화(실패하면 화면 없이 돈다)
  void orient(uint8_t r, bool flipH, bool flipV);  // display8266 의 Tft::orient 와 같은 규칙
  void backlight(bool on);

  void drawPixel(int16_t x, int16_t y, uint16_t c) override { fill(x, y, 1, 1, c); }
  void writePixel(int16_t x, int16_t y, uint16_t c) override { fill(x, y, 1, 1, c); }
  void writeFillRect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t c) override { fill(x, y, w, h, c); }
  void fillRect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t c) override { fill(x, y, w, h, c); }
  void writeFastVLine(int16_t x, int16_t y, int16_t h, uint16_t c) override { fill(x, y, 1, h, c); }
  void writeFastHLine(int16_t x, int16_t y, int16_t w, uint16_t c) override { fill(x, y, w, 1, c); }
  void drawFastVLine(int16_t x, int16_t y, int16_t h, uint16_t c) override { fill(x, y, 1, h, c); }
  void drawFastHLine(int16_t x, int16_t y, int16_t w, uint16_t c) override { fill(x, y, w, 1, c); }
  void fillScreen(uint16_t c) override { fill(0, 0, width(), height(), c); }
  void invertDisplay(bool i) override;

 private:
  void fill(int x, int y, int w, int h, uint16_t c);
  void cmd(uint8_t c, const uint8_t *d = nullptr, int n = 0);
  int xoff_ = 0, yoff_ = 0;
};
