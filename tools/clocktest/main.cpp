// 用可控的 PCF8563 寄存器响应跑实际读写路径，无需连接开发板。
#include "board/sensors.h"
#include "Wire.h"
#include "net/clock_sync.h"
#include <cstring>
#include <cstdio>
TestWire Wire;
static uint8_t registers[7] = {0x59,0x59,0x23,0x31,4,0x12,0x26};
static bool unreadable;
bool regRead(uint8_t, uint8_t, uint8_t *out, size_t n) {
  if (unreadable) return false;
  memcpy(out, registers, n);
  return true;
}
bool regWrite(uint8_t, uint8_t, uint8_t) { return true; }
bool i2cPing(uint8_t) { return true; }

int failures;
#define CHECK(x) do { if (!(x)) { ++failures; printf("FAIL %d: %s\n", __LINE__, #x); } } while (0)
int main() {
  const DateTime target{2026,12,31,23,59,59,0};
  DateTime read{};
  CHECK(rtcBegin() && rtcRead(read) && rtcTimeTrusted());
  CHECK(rtcWrite(target));
  registers[0] = 0x57;
  CHECK(!rtcWrite(target)); // I²C 应答成功，但读回慢了两秒
  unreadable = true;
  CHECK(!rtcWrite(target));
  unreadable = false;
  Wire.nack = true;
  CHECK(!rtcWrite(target));
  Wire.nack = false;
  uint8_t next[7] = {0,0,0,1,5,1,0x27};
  memcpy(registers, next, 7);
  CHECK(rtcWrite(target)); // 写后刚好跨年
  registers[0] = 0x01;
  CHECK(!rtcWrite(target));
  registers[0] = 0x80;
  int writes = Wire.writes;
  CHECK(rtcBegin() && !rtcTimeTrusted() && Wire.writes == writes);
  CHECK(rtcBegin() && !rtcTimeTrusted());
  CHECK(!rtcRead(read));
  CHECK(!rtcWrite({2026,2,29,12,0,0,0}) && Wire.writes == writes);
  registers[0] = 0x1a;
  CHECK(!rtcRead(read));
  registers[0] = 0;
  CHECK(rtcRead(read) && rtcTimeTrusted());
  using namespace clock_sync;
  History history{};
  CHECK(rtcUnix({2024,1,1,8,0,0,0}) == 1704067200LL);
  for (int64_t t = 1704067200; t < 4102416000LL; t += 86400) {
    CHECK(rtcFromUnix(t, read) && rtcUnix(read) == t);
  }
  CHECK(!rtcFromUnix(4102416000LL, read));
  writes = Wire.writes;
  const int64_t midnight = rtcUnix({2027,1,1,0,0,0,0});
  Sample fresh{midnight * 1000000 - 250000, 100};
  CHECK(!apply({}, 500000, history));  // 没有授时回调
  CHECK(!apply(fresh, 99, history));
  CHECK(!apply(fresh, 31000000, history));
  CHECK(!apply({1700000000000000LL, 0}, 100, history));
  CHECK(Wire.writes == writes && !history.entries[0].utc);
  Wire.nack = true;
  CHECK(!apply(fresh, 500000, history) && !history.entries[0].utc);
  Wire.nack = false;
  CHECK(!apply(fresh, 2500000, history) && !history.entries[0].utc);
  CHECK(apply(fresh, 500000, history) && history.entries[0].utc == midnight);
  CHECK(history.entries[0].correction == 0);
  CHECK(apply(fresh, 100, history) && history.entries[0].correction == -1);
  CHECK(history.entries[1].utc == midnight);
  for (int i = 0; i < capacity + 2; ++i) history.append(midnight + i, true, midnight);
  CHECK(history.entries[0].correction == capacity + 1 && history.entries[capacity - 1].correction == 2);
  history.append(midnight, false, 0);
  CHECK(history.entries[0].correction == unknown);
  printf("RTC: %d failures\n", failures);
  return failures ? 1 : 0;
}
