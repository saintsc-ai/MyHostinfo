// Adafruit_GFX 가 바라는 아두이노 Print 의 최소판(글자를 write(uint8_t) 로 한 자씩 넘긴다).
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "WString.h"

class Print {
 public:
  virtual ~Print() {}
  virtual size_t write(uint8_t c) = 0;
  virtual size_t write(const uint8_t *b, size_t n) {
    size_t r = 0;
    while (n--) r += write(*b++);
    return r;
  }
  size_t write(const char *s) { return s ? write((const uint8_t *)s, strlen(s)) : 0; }
  size_t print(const char *s) { return write(s); }
  size_t print(const String &s) { return write((const uint8_t *)s.c_str(), s.length()); }
  size_t print(char c) { return write((uint8_t)c); }
};
