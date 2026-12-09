// ST7789 on esp_lcd (SPI2, DMA). 띠 버퍼 하나로 한 번에 한 전송씩 보낸다(sdc2-desk-clock tft_idf.cpp 의 방식).
// 실패하면 dead = true 로 두고 그리기를 모두 건너뛴다(화면이 죽어도 시계·네트워크는 돈다).
#include "tft.h"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_io.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#define PIN_SCLK 1
#define PIN_MOSI 2
#define PIN_DC 0
#define PIN_RST 3
#define PIN_BL 5
#define STRIP_PX 1024   // DMA 한 번에 보낼 픽셀(2KB)

#define MADCTL_MY 0x80
#define MADCTL_MX 0x40
#define MADCTL_MV 0x20

static esp_lcd_panel_io_handle_t io;
static SemaphoreHandle_t done;
static uint16_t *strip;
static bool ready, dead;

static bool IRAM_ATTR trans_done(esp_lcd_panel_io_handle_t, esp_lcd_panel_io_event_data_t *, void *) {
  BaseType_t w = pdFALSE;
  xSemaphoreGiveFromISR(done, &w);
  return w == pdTRUE;
}

void Tft::cmd(uint8_t c, const uint8_t *d, int n) {
  if (ready && !dead && esp_lcd_panel_io_tx_param(io, c, d, n) != ESP_OK) dead = true;
}

void Tft::backlight(bool on) { gpio_set_level(gpio_num_t(PIN_BL), on ? 0 : 1); }

bool Tft::begin() {
  if (ready || dead) return ready;
  gpio_config_t g = {};
  g.pin_bit_mask = (1ULL << PIN_BL) | (1ULL << PIN_RST);
  g.mode = GPIO_MODE_OUTPUT;
  if (gpio_config(&g) != ESP_OK) return !(dead = true);
  backlight(false);
  done = xSemaphoreCreateBinary();
  strip = static_cast<uint16_t *>(heap_caps_malloc(STRIP_PX * sizeof(uint16_t), MALLOC_CAP_DMA));
  if (!done || !strip) return !(dead = true);
  spi_bus_config_t bc = {};
  bc.mosi_io_num = PIN_MOSI;
  bc.miso_io_num = -1;
  bc.sclk_io_num = PIN_SCLK;
  bc.quadwp_io_num = -1;
  bc.quadhd_io_num = -1;
  bc.max_transfer_sz = STRIP_PX * int(sizeof(uint16_t));
  if (spi_bus_initialize(SPI2_HOST, &bc, SPI_DMA_CH_AUTO) != ESP_OK) return !(dead = true);
  esp_lcd_panel_io_spi_config_t ic = {};
  ic.cs_gpio_num = -1;
  ic.dc_gpio_num = PIN_DC;
  ic.spi_mode = 3;
  ic.pclk_hz = 40 * 1000 * 1000;
  ic.trans_queue_depth = 1;
  ic.on_color_trans_done = trans_done;
  ic.lcd_cmd_bits = 8;
  ic.lcd_param_bits = 8;
  if (esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)SPI2_HOST, &ic, &io) != ESP_OK) return !(dead = true);
  gpio_set_level(gpio_num_t(PIN_RST), 0);
  vTaskDelay(pdMS_TO_TICKS(20));
  gpio_set_level(gpio_num_t(PIN_RST), 1);
  vTaskDelay(pdMS_TO_TICKS(120));
  ready = true;
  // Adafruit_ST7789 의 generic 초기화와 같은 순서
  cmd(0x01);   // SWRESET
  vTaskDelay(pdMS_TO_TICKS(150));
  cmd(0x11);   // SLPOUT
  vTaskDelay(pdMS_TO_TICKS(120));
  const uint8_t colmod = 0x55;   // 16비트 RGB565
  cmd(0x3A, &colmod, 1);
  vTaskDelay(pdMS_TO_TICKS(10));
  cmd(0x21);   // INVON — 이 IPS 패널은 반전해야 바탕이 검다
  cmd(0x13);   // NORON
  vTaskDelay(pdMS_TO_TICKS(10));
  orient(2, false, false);
  fill(0, 0, 240, 240, 0);
  cmd(0x29);   // DISPON
  vTaskDelay(pdMS_TO_TICKS(10));
  return !dead;
}

void Tft::invertDisplay(bool i) { cmd(i ? 0x21 : 0x20); }

// 240x240 패널은 320 줄 RAM 중 아래 80 줄을 비운다(Adafruit_ST7789: colstart = colstart2 = 0, rowstart = 80, rowstart2 = 0).
void Tft::orient(uint8_t r, bool flipH, bool flipV) {
  setRotation(r);
  static const uint8_t base[4] = {MADCTL_MX | MADCTL_MY, MADCTL_MY | MADCTL_MV, 0, MADCTL_MX | MADCTL_MV};
  uint8_t m = base[rotation & 3];
  bool mv = m & MADCTL_MV;
  if (flipH) m ^= mv ? MADCTL_MY : MADCTL_MX;
  if (flipV) m ^= mv ? MADCTL_MX : MADCTL_MY;
  int colOff = 0, rowOff = (m & MADCTL_MY) ? 80 : 0;
  xoff_ = mv ? rowOff : colOff;
  yoff_ = mv ? colOff : rowOff;
  cmd(0x36, &m, 1);   // MADCTL, RGB 순서
}

static inline uint16_t be(uint16_t v) { return uint16_t((v << 8) | (v >> 8)); }   // 패널은 큰 끝(big-endian) 픽셀

void Tft::fill(int x, int y, int w, int h, uint16_t c) {
  if (!ready || dead) return;
  if (x < 0) { w += x; x = 0; }
  if (y < 0) { h += y; y = 0; }
  if (x + w > width()) w = width() - x;
  if (y + h > height()) h = height() - y;
  if (w <= 0 || h <= 0) return;
  int x0 = x + xoff_, x1 = x0 + w - 1, y0 = y + yoff_, y1 = y0 + h - 1;
  const uint8_t ca[4] = {uint8_t(x0 >> 8), uint8_t(x0), uint8_t(x1 >> 8), uint8_t(x1)};
  const uint8_t ra[4] = {uint8_t(y0 >> 8), uint8_t(y0), uint8_t(y1 >> 8), uint8_t(y1)};
  cmd(0x2A, ca, 4);
  cmd(0x2B, ra, 4);
  uint32_t n = uint32_t(w) * uint32_t(h);
  uint16_t v = be(c);
  size_t m0 = n < STRIP_PX ? n : STRIP_PX;
  for (size_t i = 0; i < m0; i++) strip[i] = v;
  bool first = true;
  while (n && !dead) {
    size_t m = n < STRIP_PX ? n : STRIP_PX;
    if (esp_lcd_panel_io_tx_color(io, first ? 0x2C : -1, strip, m * sizeof(uint16_t)) != ESP_OK ||
        xSemaphoreTake(done, pdMS_TO_TICKS(500)) != pdTRUE) {
      dead = true;
      return;
    }
    first = false;
    n -= uint32_t(m);
  }
}
