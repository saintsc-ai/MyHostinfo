// 아두이노 코어 없이 Adafruit_GFX·화면 코드가 쓰는 이름만 채운다(ESP-IDF, ESP32-C2).
#pragma once
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <ctype.h>
#include <algorithm>
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "WString.h"
#include "Print.h"

#ifndef ARDUINO
#define ARDUINO 10607
#endif
#define PROGMEM
#define F(s) (s)
#ifndef PI
#define PI 3.14159265358979f
#endif
class __FlashStringHelper;
using std::max;
using std::min;

static inline uint32_t millis() { return (uint32_t)(esp_timer_get_time() / 1000); }
static inline void delay(uint32_t ms) { vTaskDelay(pdMS_TO_TICKS(ms ? ms : 1)); }
static inline bool isDigit(char c) { return c >= '0' && c <= '9'; }
