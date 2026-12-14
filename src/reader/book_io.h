#pragma once
// TF 卡读写适配器。挂载会话由调用方持有，所有文件应在卸载前关闭。
#include <algorithm>
#include <esp_heap_caps.h>

#include "board/storage.h"
#include "import.h"
#include "layout.h"

namespace bookio {

// 原文件的指纹：大小、修改时间、开头 4KB 的哈希
inline BookStamp stampOf(File &f) {
  BookStamp s;
  s.size = f.size();
  s.time = (uint32_t)f.getLastWrite();
  uint8_t b[512];
  uint32_t h = 2166136261u, left = 4096;
  f.seek(0);
  while (left) {
    int r = f.read(b, left < sizeof(b) ? left : sizeof(b));
    if (r <= 0) break;
    for (int i = 0; i < r; i++) h = (h ^ b[i]) * 16777619u;
    left -= r;
  }
  f.seek(0);
  s.hash = h;
  return s;
}

// 大块缓冲通常在 PSRAM。通过对齐的内部内存传整块扇区，避免 SD 驱动
// 为外部地址反复拆成单扇区传输。内存紧张时仍使用普通文件接口。
struct TransferBuffer {
  uint8_t *data = nullptr;
  size_t size = 0;
  TransferBuffer() {
    for (size_t n : {16384u, 8192u, 4096u}) {
      if (heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) < n + 32768) continue;
      data = (uint8_t *)heap_caps_malloc(n, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA | MALLOC_CAP_8BIT);
      if (data) { size = n; break; }
    }
  }
  ~TransferBuffer() { free(data); }
  TransferBuffer(const TransferBuffer &) = delete;
  TransferBuffer &operator=(const TransferBuffer &) = delete;

  size_t read(File &f, uint8_t *dst, size_t len) {
    if (!data) return f.read(dst, len);
    size_t done = 0;
    while (done < len) {
      size_t n = std::min(size, len - done);
      size_t got = f.read(data, n);
      if (!got || got > n) break;
      memcpy(dst + done, data, got);
      done += got;
      if (got != n) break;
    }
    return done;
  }
};

struct FileSink : TextSink {
  File &f;
  TransferBuffer buf;
  size_t used = 0;
  explicit FileSink(File &file) : f(file) {}
  bool flush() {
    if (used && f.write(buf.data, used) != used) return false;
    used = 0;
    return true;
  }
  bool write(const char *p, uint32_t n) override {
    if (!buf.data) return f.write((const uint8_t *)p, n) == n;
    while (n) {
      size_t fill = std::min<size_t>(n, buf.size - used);
      memcpy(buf.data + used, p, fill);
      p += fill;
      n -= fill;
      used += fill;
      if (used == buf.size && !flush()) return false;
    }
    return true;
  }
};

struct FileBytes : ByteSource {
  File &f;
  TransferBuffer transfer;
  explicit FileBytes(File &file) : f(file) {}
  uint32_t size() override { return f.size(); }
  int read(uint8_t *buf, uint32_t n) override { return (int)transfer.read(f, buf, n); }
};

struct FileEpub : EpubSource {
  File &f;
  explicit FileEpub(File &file) : f(file) {}
  uint32_t size() override { return f.size(); }
  bool read(uint32_t off, void *buf, uint32_t n) override { return f.seek(off) && f.read((uint8_t *)buf, n) == n; }
};

struct FileText : TextReader {
  File &f;
  TransferBuffer transfer;
  uint32_t pos = 0;
  explicit FileText(File &file) : f(file) {}
  bool read(uint32_t off, char *buf, uint32_t n) override {
    if (off != pos && !f.seek(off)) return false;
    if (transfer.read(f, (uint8_t *)buf, n) != n) return false;
    pos = off + n;
    return true;
  }
};

// 调用方先确认窗口未命中，再挂卡。文件句柄先于 SdSession 析构。
struct SdText : TextReader {
  File f;
  explicit SdText(const String &path) : f(SD_MMC.open(path)) {}
  bool read(uint32_t off, char *buf, uint32_t n) override {
    return f && f.seek(off) && f.read((uint8_t *)buf, n) == n;
  }
};

// 打开书时（读卡、转码、解 EPUB）CPU 开到 240MHz，完了恢复
struct CpuBoost {
  uint32_t old;
  CpuBoost() : old(getCpuFrequencyMhz()) { setCpuFrequencyMhz(240); }
  ~CpuBoost() { setCpuFrequencyMhz(old); }
};

}  // namespace bookio
