// 아두이노 String 의 필요한 부분만 std::string 위에 다시 만든 것(SDC2 = ESP-IDF, 아두이노 코어 없음).
// display8266/src/main.cpp 의 화면 코드가 그대로 돌게 같은 이름·같은 동작(없는 위치는 -1, 범위 밖은 잘라 냄)으로 둔다.
// newlib nano 의 printf 는 %f·64비트를 못 찍어서 실수는 직접 자리수를 만든다.
#pragma once
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <string>

class String {
 public:
  String() {}
  String(const char *s) : s_(s ? s : "") {}
  String(const std::string &s) : s_(s) {}
  String(const char *s, size_t n) : s_(s, n) {}
  explicit String(char c) : s_(1, c) {}
  explicit String(int v) : s_(num((long)v)) {}
  explicit String(unsigned int v) : s_(unum((unsigned long)v)) {}
  explicit String(long v) : s_(num(v)) {}
  explicit String(unsigned long v) : s_(unum(v)) {}
  String(float v, int dec) : s_(fnum(v, dec)) {}
  String(double v, int dec) : s_(fnum((float)v, dec)) {}

  size_t length() const { return s_.size(); }
  bool isEmpty() const { return s_.empty(); }
  const char *c_str() const { return s_.c_str(); }
  const std::string &str() const { return s_; }
  void reserve(size_t n) { s_.reserve(n); }
  char operator[](size_t i) const { return i < s_.size() ? s_[i] : 0; }
  char charAt(size_t i) const { return (*this)[i]; }

  int indexOf(char c, int from = 0) const { return pos(s_.find(c, from < 0 ? 0 : from)); }
  int indexOf(const String &t, int from = 0) const { return pos(s_.find(t.s_, from < 0 ? 0 : from)); }
  int indexOf(const char *t, int from = 0) const { return pos(s_.find(t, from < 0 ? 0 : from)); }
  int lastIndexOf(char c) const { return pos(s_.rfind(c)); }
  int lastIndexOf(char c, int from) const { return from < 0 ? -1 : pos(s_.rfind(c, from)); }
  String substring(int a) const { return substring(a, (int)s_.size()); }
  String substring(int a, int b) const {   // 아두이노처럼 음수는 아주 큰 수(= 끝)로 본다
    int n = (int)s_.size();
    if (a < 0) a = n;
    if (b < 0) b = n;
    if (a > b) { int t = a; a = b; b = t; }
    if (b > n) b = n;
    if (a >= n) return String();
    return String(s_.substr(a, b - a));
  }
  bool startsWith(const String &p) const { return s_.compare(0, p.s_.size(), p.s_) == 0 && s_.size() >= p.s_.size(); }
  bool endsWith(const String &p) const {
    return s_.size() >= p.s_.size() && s_.compare(s_.size() - p.s_.size(), p.s_.size(), p.s_) == 0;
  }
  void trim() {
    size_t a = 0, b = s_.size();
    while (a < b && isspace((unsigned char)s_[a])) a++;
    while (b > a && isspace((unsigned char)s_[b - 1])) b--;
    s_ = s_.substr(a, b - a);
  }
  void replace(const String &f, const String &t) {
    if (f.s_.empty()) return;
    for (size_t i = 0; (i = s_.find(f.s_, i)) != std::string::npos; i += t.s_.size()) s_.replace(i, f.s_.size(), t.s_);
  }
  long toInt() const { return strtol(s_.c_str(), nullptr, 10); }
  float toFloat() const { return strtof(s_.c_str(), nullptr); }

  String &operator+=(const String &o) { s_ += o.s_; return *this; }
  String &operator+=(const char *o) { s_ += o ? o : ""; return *this; }
  String &operator+=(char c) { s_ += c; return *this; }
  bool operator==(const String &o) const { return s_ == o.s_; }
  bool operator==(const char *o) const { return s_ == (o ? o : ""); }
  bool operator!=(const String &o) const { return s_ != o.s_; }
  bool operator!=(const char *o) const { return !(*this == o); }

  friend String operator+(const String &a, const String &b) { return String(a.s_ + b.s_); }
  friend String operator+(const String &a, const char *b) { return String(a.s_ + (b ? b : "")); }
  friend String operator+(const char *a, const String &b) { return String(std::string(a ? a : "") + b.s_); }
  friend String operator+(const String &a, char c) { return String(a.s_ + c); }

 private:
  std::string s_;
  static int pos(size_t p) { return p == std::string::npos ? -1 : (int)p; }
  static std::string unum(unsigned long v) {
    char b[12];
    int i = sizeof b;
    b[--i] = 0;
    do { b[--i] = char('0' + v % 10); v /= 10; } while (v);
    return std::string(b + i);
  }
  static std::string num(long v) { return v < 0 ? "-" + unum(0UL - (unsigned long)v) : unum((unsigned long)v); }
  static std::string fnum(float v, int dec) {   // 반올림, 소수점 아래 dec 자리(0~6)
    if (v != v) return "nan";
    if (dec < 0) dec = 0;
    if (dec > 6) dec = 6;
    unsigned long scale = 1;
    for (int i = 0; i < dec; i++) scale *= 10;
    bool neg = v < 0;
    float a = neg ? -v : v;
    unsigned long n = (unsigned long)(a * scale + 0.5f);
    std::string r = unum(n / scale);
    if (dec) {
      std::string f = unum(n % scale);
      r += "." + std::string(dec - f.size(), '0') + f;
    }
    return (neg && n) ? "-" + r : r;
  }
};
