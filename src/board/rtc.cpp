// PCF8563 保存北京时间。读写都以芯片状态为准，不能用编译时间清掉 VL。
#include <Wire.h>
#ifdef ESP32
#include <sys/time.h>
#endif
#include "config.h"
#include "i2c.h"
#include "sensors.h"

static bool s_timeTrusted = false;
static uint8_t bin2bcd(uint8_t v) { return (v / 10) * 16 + v % 10; }
static uint8_t bcd2bin(uint8_t v) {
  if ((v & 15) > 9 || (v >> 4) > 9) return 255;
  return (v >> 4) * 10 + (v & 15);
}

int daysInMonth(int y, int m) {
  static const int D[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  if (m < 1 || m > 12) return 0;
  if (m == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0)) return 29;
  return D[m - 1];
}

static bool valid(const DateTime &t) {
  return t.year >= 2024 && t.year <= 2099 && t.day >= 1 && t.day <= daysInMonth(t.year, t.month) &&
         t.hour < 24 && t.minute < 60 && t.second < 60;
}

// 仅处理 2000～2099 年。用 64 位计算，不依赖系统时区或 time_t 的宽度。
static int daysSince2000(int y, int m, int d) {
  int days = 365 * (y - 2000) + (y - 2000 + 3) / 4 + d - 1;
  for (int i = 1; i < m; ++i) days += daysInMonth(y, i);
  return days;
}

uint8_t weekdayOf(int y, int m, int d) {
  return (daysSince2000(y, m, d) + 6) % 7;
}

static constexpr int64_t EPOCH = 946684800LL - 8 * 3600;  // 北京时间 2000-01-01 零点
int64_t rtcUnix(const DateTime &t) {
  return EPOCH + daysSince2000(t.year, t.month, t.day) * 86400LL + t.hour * 3600 + t.minute * 60 + t.second;
}

bool rtcFromUnix(int64_t utc, DateTime &out) {
  if (utc < EPOCH || utc >= EPOCH + 36525LL * 86400) return false;
  int days = (utc - EPOCH) / 86400;
  int seconds = (utc - EPOCH) % 86400;
  int y = 2000, m = 1;
  while (days >= 365 + (y % 4 == 0)) { days -= 365 + (y % 4 == 0); ++y; }
  while (days >= daysInMonth(y, m)) { days -= daysInMonth(y, m); ++m; }
  DateTime t{(uint16_t)y, (uint8_t)m, (uint8_t)(days + 1), (uint8_t)(seconds / 3600),
             (uint8_t)(seconds / 60 % 60), (uint8_t)(seconds % 60), weekdayOf(y, m, days + 1)};
  if (!valid(t)) return false;
  out = t;
  return true;
}

// 系统时钟供 TLS 等库使用，绝不把它当作授时结果回写芯片。
static void seedSystemClock(const DateTime &t) {
#ifdef ESP32
  int64_t utc = rtcUnix(t);
  if ((int64_t)(time_t)utc != utc) return;
  timeval tv{(time_t)utc, 0};
  settimeofday(&tv, nullptr);
#else
  (void)t;
#endif
}

bool rtcWrite(const DateTime &t) {
  if (!valid(t)) return false;
  Wire.beginTransmission(ADDR_RTC);
  Wire.write(0x02);
  Wire.write(bin2bcd(t.second));
  Wire.write(bin2bcd(t.minute));
  Wire.write(bin2bcd(t.hour));
  Wire.write(bin2bcd(t.day));
  Wire.write(weekdayOf(t.year, t.month, t.day));
  Wire.write(bin2bcd(t.month));
  Wire.write(bin2bcd(t.year - 2000));
  if (Wire.endTransmission() != 0) return false;
  DateTime actual{};
  if (!rtcRead(actual)) return false;
  int64_t delta = rtcUnix(actual) - rtcUnix(t);
  if (delta < 0 || delta > 1) return false;
  seedSystemClock(actual);
  return true;
}

bool rtcBegin() {
  s_timeTrusted = false;
  if (!i2cPing(ADDR_RTC)) return false;
  regWrite(ADDR_RTC, 0x00, 0x00);
  regWrite(ADDR_RTC, 0x01, 0x00);
  regWrite(ADDR_RTC, 0x0D, 0x00);
  regWrite(ADDR_RTC, 0x0E, 0x03);
  DateTime t{};
  if (rtcRead(t)) seedSystemClock(t);
  return true;  // 芯片有应答时允许后续校时修复无效的日期
}

bool rtcRead(DateTime &t) {
  uint8_t r[7];
  if (!regRead(ADDR_RTC, 0x02, r, 7)) return false;
  DateTime next{(uint16_t)(2000 + bcd2bin(r[6])), bcd2bin(r[5] & 0x1F), bcd2bin(r[3] & 0x3F),
                bcd2bin(r[2] & 0x3F), bcd2bin(r[1] & 0x7F), bcd2bin(r[0] & 0x7F), (uint8_t)(r[4] & 7)};
  s_timeTrusted = !(r[0] & 0x80) && valid(next) && next.weekday < 7;
  if (s_timeTrusted) t = next;
  return s_timeTrusted;
}

bool rtcTimeTrusted() { return s_timeTrusted; }
