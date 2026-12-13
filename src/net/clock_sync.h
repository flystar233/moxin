#pragma once

#include "board/sensors.h"

namespace clock_sync {

// 只接受本次 SNTP 回调传出的 UTC。主循环可能正忙于刷屏，用单调时钟补偿等待时间。
struct Sample {
  int64_t utcUs;
  int64_t receivedUs;
};

constexpr int capacity = 8;
constexpr int64_t unknown = INT64_MIN;
struct Entry {
  int64_t utc;
  int64_t correction;
};

struct History {
  Entry entries[capacity];

  void append(int64_t utc, bool hadTime, int64_t before) {
    for (int i = capacity - 1; i > 0; --i) entries[i] = entries[i - 1];
    entries[0] = {utc, hadTime ? utc - before : unknown};
  }
};

inline bool apply(const Sample &sample, int64_t nowUs, History &history) {
  int64_t elapsed = nowUs - sample.receivedUs;
  if (sample.utcUs <= 0 || elapsed < 0 || elapsed > 30000000) return false;
  int64_t utc = (sample.utcUs + elapsed) / 1000000;
  DateTime target{}, before{};
  if (!rtcFromUnix(utc, target)) return false;
  bool hadTime = rtcRead(before);
  if (!rtcWrite(target)) return false;
  history.append(utc, hadTime, hadTime ? rtcUnix(before) : 0);
  return true;
}

}  // namespace clock_sync
