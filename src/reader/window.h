#pragma once
// 阅读窗口：正文里一段连续的字放在内存里。要的范围不在窗口里，就以它为中心重新取一段；
// 和旧窗口重叠的部分在内存里挪过去，只从卡上读新的部分（顺着往后读时每次只读半个窗口）。
// 纯 C++，电脑上能测（tools/readertest）。
#include "layout.h"

class TextWindow {
 public:
  typedef void *(*AllocFn)(size_t);
  explicit TextWindow(AllocFn alloc) : alloc_(alloc) {}
  TextWindow(const TextWindow &) = delete;
  TextWindow &operator=(const TextWindow &) = delete;
  ~TextWindow() { release(); }
  // 换书：total = 正文长度，cap = 窗口大小（会按 total 截）
  void reset(uint32_t total, uint32_t cap);
  void release();                   // 放掉内存（以后 ensure 会重新分配）
  // 当前分配的窗口大小，0 表示尚未分配或分配失败。
  uint32_t capacity() const { return cap_; }
  void limit(uint32_t bytes);
  bool covers(uint32_t from, uint32_t to) const;
  // 保证 [from, to) 在窗口里（to 超过全书就截到全书末尾）
  bool ensure(uint32_t from, uint32_t to, TextReader &rd);
  const TextSpan &span() const { return span_; }
  bool whole() const { return span_.len && span_.base == 0 && span_.len == total_; }

 private:
  bool allocate(uint32_t bytes);
  AllocFn alloc_;
  char *buf_ = nullptr;
  uint32_t ceiling_ = 0;
  uint32_t total_ = 0, cap_ = 0;
  TextSpan span_;
};
