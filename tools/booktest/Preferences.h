#pragma once
#include "Arduino.h"

struct Preferences {
  std::map<String, String> data;
  void begin(const char *, bool) {}
  bool isKey(const char *k) { return data.count(k); }
  bool remove(const char *k) { return data.erase(k); }
  String getString(const char *k, const String &v) { return isKey(k) ? data.at(k) : v; }
  uint32_t getUInt(const char *k, uint32_t v) { return isKey(k) ? std::stoul(data.at(k)) : v; }
  uint16_t getUShort(const char *k, uint16_t v) { return getUInt(k, v); }
  void putString(const char *k, const String &v) { data[k] = v; }
  void putUInt(const char *k, uint32_t v) { data[k] = std::to_string(v); }
  void putUShort(const char *k, uint16_t v) { putUInt(k, v); }
};
