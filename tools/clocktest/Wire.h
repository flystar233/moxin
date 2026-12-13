#pragma once
#include <cstdint>
struct TestWire {
  uint8_t data[8] = {};
  int pos = 0, writes = 0;
  bool nack = false;
  void beginTransmission(uint8_t) { pos = 0; }
  void write(uint8_t b) { data[pos++] = b; }
  int endTransmission() { ++writes; return nack; }
};
extern TestWire Wire;
