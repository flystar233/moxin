#pragma once
#include <stdint.h>

namespace runtime {
enum class TapAction : uint8_t { None, TurnPage, TogglePause };

inline TapAction tapAction(bool ttsActive, bool tapTurn, bool ttsTapPause) {
  if (ttsActive) return ttsTapPause ? TapAction::TogglePause : TapAction::None;
  return tapTurn ? TapAction::TurnPage : TapAction::None;
}

// 第 2 次低电压时只触发一次，计数跨深睡保留。
inline bool cutoff(uint8_t &count, bool low) {
  if (!low) count = 0;
  else if (count < 2) return ++count == 2;
  return false;
}

inline int interval(int mode, int start, int end, int hour, bool trusted) {
  if (mode == 1) return 5;
  bool night = start < end ? hour >= start && hour < end : start != end && (hour >= start || hour < end);
  return mode == 2 && trusted && night ? 30 : 10;
}

inline uint32_t wakeSeconds(int step, int minute, int second) {
  return (step - minute % step) * 60 - second % 60 + 1;
}

inline bool sampleDue(int step, int elapsedMinutes) {
  // 标准和夜间档随时钟一起采样。只有 5 分钟档复用读数，约 15 分钟测一次。
  return step != 5 || elapsedMinutes >= 15;
}

struct Progress {
  bool dirty = false;
  uint32_t changed = 0;
  void mark(uint32_t now) { changed = now; dirty = true; }
  bool due(uint32_t now) const { return dirty && now - changed >= 4000; }
  void clear() { dirty = false; }
};

// 每条退出通知只能消费一次。超时后下次继续等剩余的任务。
template<class Take> bool join(int &remaining, Take take) {
  while (remaining) {
    if (!take()) return false;
    --remaining;
  }
  return true;
}

template<class Disk, class Path> bool recoverFile(Disk &disk, const Path &path) {
  Path backup = path + ".mx-old";
  if (!disk.exists(backup)) return disk.exists(path);
  return disk.exists(path) ? disk.remove(backup) : disk.rename(backup, path);
}

template<class Disk, class Path> bool replaceFile(Disk &disk, const Path &path) {
  Path backup = path + ".mx-old", tmp = path + ".part";
  if (disk.exists(backup) || !disk.exists(tmp)) return false;
  bool hadFile = disk.exists(path);
  if (hadFile && !disk.rename(path, backup)) return false;
  bool ok = disk.rename(tmp, path);
  if (hadFile) recoverFile(disk, path);
  return ok;
}
}  // namespace runtime
