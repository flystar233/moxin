#pragma once
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

struct String : std::string {
  using std::string::string;
  String(const std::string &s) : std::string(s) {}
  int lastIndexOf(char c) const { return int(rfind(c)); }
  bool startsWith(const String &s) const { return find(s) == 0; }
  bool endsWith(const String &s) const { return size() >= s.size() && compare(size()-s.size(), s.size(), s) == 0; }
  String substring(size_t start, size_t end = npos) const { return substr(start, end-start); }
  void toLowerCase() { for (auto &c : *this) c = std::tolower((unsigned char)c); }
  void concat(const char *s, size_t n) { append(s, n); }
};
using std::min;
using std::max;
inline int constrain(int x, int lo, int hi) { return std::clamp(x, lo, hi); }
inline uint32_t millis() { return 0; }
inline int getCpuFrequencyMhz() { return 240; }
inline void setCpuFrequencyMhz(int) {}
inline void *ps_malloc(size_t n) { return malloc(n); }
inline struct Log {
  void printf(const char *, ...) {}
  void println(const char *) {}
} Serial;
