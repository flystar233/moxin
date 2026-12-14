#pragma once

#include <stdint.h>
#include <string.h>
#include <vector>

#include "text/utf8.h"

namespace toc {
constexpr int quickThreshold = 80;

// 只读明确的章号，卷名、序言等仍然保留为可选项。
inline int number(const char *title, uint32_t *suffix = nullptr) {
  if (strncmp(title, "第", 3) != 0) return 0;
  uint32_t i = 3, n = strlen(title);
  int sum = 0, digit = 0;
  while (i < n && i <= 39) {
    uint32_t c = utf8Next(title, n, i);
    if (c == U'章' || c == U'回' || c == U'节' || c == U'節') {
      if (suffix) *suffix = i;
      return sum + digit;
    }
    int unit = c == U'十' ? 10 : c == U'百' ? 100 : c == U'千' ? 1000 : 0;
    if (unit) {
      sum += (digit ? digit : 1) * unit;
      digit = 0;
    } else if (c == U'万' || c == U'萬') {
      if (sum + digit > 9) return 0;
      sum = (sum + digit) * 10000;
      digit = 0;
    } else {
      int d = -1;
      if (c >= '0' && c <= '9') d = c - '0';
      else if (c >= 0xff10 && c <= 0xff19) d = c - 0xff10;
      else if (c == U'两' || c == U'兩') d = 2;
      else if (c == U'〇') d = 0;
      else {
        const uint32_t digits[] = {U'零',U'一',U'二',U'三',U'四',U'五',U'六',U'七',U'八',U'九'};
        for (int j = 0; j < 10; ++j) if (c == digits[j]) d = j;
      }
      if (d < 0) return 0;
      digit = digit * 10 + d;
    }
    if (sum + digit > 99999) return 0;
  }
  return 0;
}

// 半开区间 [first,end)，不把章号当成数组下标。重号和未编号标题都可访问。
struct Range {
  int first, end, low, high;
  bool contains(int row) const { return row >= first && row < end; }
};
template <class Number>
void split(std::vector<Range> &out, int first, int end, int step, Number get) {
  out.clear();
  int lo = 0, hi = 0;
  for (int i = first; i < end; ++i) {
    const int n = get(i);
    if (i > first && ((n && lo && ((lo-1)/step != (n-1)/step || n < hi)) ||
                      i-first >= step + (lo ? step/2 : 0))) {
      out.push_back({first, i, lo, hi});
      first = i;
      lo = hi = 0;
    }
    if (n) { if (!lo) lo = n; hi = n; }
  }
  if (first < end) out.push_back({first, end, lo, hi});
}
} // namespace toc
