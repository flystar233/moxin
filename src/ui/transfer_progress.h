#pragma once

#include <stdint.h>

// 按实际接收的字节数显示。总长度未知时只显示已收大小，提交前不报 100%。
namespace transfer {
inline int percent(uint32_t bytes, uint32_t total) {
  if (!total || bytes > total) return -1;
  if (bytes == total) return 99;
  return int(uint64_t(bytes) * 100 / total);
}

struct Cadence {
  uint32_t at, last;
  bool due(uint32_t now, uint32_t bytes, uint32_t total) {
    if (bytes <= last || (total && bytes == total)) return false;
    uint32_t elapsed = now - at;
    // 短文件直接报结果。大文件最多每五秒刷一次，慢速时也要让人知道仍在接收。
    if (elapsed < (last ? 5000u : 500u)) return false;
    if (total && elapsed < 15000) {
      // 临近完成就等保存结果，避免最后两次局刷连在一起。
      if (uint64_t(bytes) * 100 >= uint64_t(total) * 97) return false;
      if (last && uint64_t(bytes - last) * 10 < total) return false;
    }
    at = now;
    last = bytes;
    return true;
  }
};
}  // namespace transfer
