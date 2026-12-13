#pragma once
#include "glyph.h"
#include <string.h>

// 只保存字形本身，跨深睡时不保留 PSRAM 或文件指针。
template <unsigned capacity>
class GlyphCache {
 public:
  void clear() { used_ = next_ = 0; }
  bool find(uint32_t cp, Glyph &out) const {
    for (unsigned i = 0; i < used_; ++i) {
      if (slots_[i].cp == cp) {
        out = slots_[i].g;
        out.bits = slots_[i].bits;
        return true;
      }
    }
    return false;
  }
  void put(uint32_t cp, const Glyph &g) {
    unsigned n = ((g.w + 7u) / 8) * g.h;
    if (n > sizeof(slots_[0].bits)) return;
    Slot &s = slots_[next_];
    s.cp = cp;
    s.g = g;
    s.g.bits = nullptr;
    if (n) memcpy(s.bits, g.bits, n);
    next_ = (next_ + 1) % capacity;
    if (used_ < capacity) ++used_;
  }
 private:
  struct Slot {
    uint32_t cp;
    Glyph g;
    uint8_t bits[160];
  };
  unsigned used_, next_;
  Slot slots_[capacity];
};


inline uint32_t efntRead32(const uint8_t *p) {
  return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24);
}

// 安装前检查整个索引和点阵边界，防止损坏的字库替换掉正常字库。
inline bool validBoardData(const uint8_t *data, uint32_t size) {
  if (!data || size < 32 || memcmp(data, "EFNT\x01\x1c", 6)) return false;
  uint32_t count = efntRead32(data + 12), index = efntRead32(data + 16), base = efntRead32(data + 20);
  if (index < 32 || base > size || index > base || !count || count > (base - index) / 16) return false;
  uint32_t prev = 0;
  for (uint32_t i = 0; i < count; ++i) {
    const uint8_t *e = data + index + i * 16;
    uint32_t cp = efntRead32(e), off = efntRead32(e + 4), n = ((e[8] + 7u) / 8) * e[9];
    if ((i && cp <= prev) || cp > 0x10ffff || off > size - base || n > size - base - off) return false;
    prev = cp;
  }
  return true;
}

// 文楷 28 / 24 EFNT v1。索引可一次读入 PSRAM，位图只读当前需要的字。
class BoardGlyphs {
 public:
  bool begin(const uint8_t *header, uint32_t length) {
    if (length < 32 || memcmp(header, "EFNT\x01", 5) || (header[5] != 28 && header[5] != 24)) return false;
    size_ = header[5];
    count_ = efntRead32(header + 12);
    index_ = efntRead32(header + 16);
    base_ = efntRead32(header + 20);
    length_ = length;
    cache_.clear();
    return count_ && index_ >= 32 && index_ <= base_ && base_ <= length &&
           count_ <= (base_ - index_) / 16;
  }

  uint8_t size() const { return size_; }
  uint32_t indexOffset() const { return index_; }
  uint32_t indexBytes() const { return count_ * 16; }

  template <class Read>
  bool lookup(uint32_t cp, Glyph &out, Read read, const uint8_t *index = nullptr) {
    if (cache_.find(cp, out)) return out.adv != 0;
    uint32_t lo = 0, hi = count_;
    while (lo < hi) {
      uint32_t mid = lo + (hi - lo) / 2;
      uint8_t entry[16];
      const uint8_t *e = index ? index + mid * 16 : entry;
      if (!index && !read(index_ + mid * 16, entry, sizeof(entry))) return false;
      uint32_t found = efntRead32(e);
      if (found < cp) lo = mid + 1;
      else if (found > cp) hi = mid;
      else {
        uint32_t off = efntRead32(e + 4), n = ((e[8] + 7u) / 8) * e[9];
        uint8_t bits[160];
        if (!e[12] || n > sizeof(bits) || off > length_ - base_ || n > length_ - base_ - off)
          return false;
        if (n && !read(base_ + off, bits, n)) return false;
        cache_.put(cp, {e[8], e[9], (int8_t)e[10], (int8_t)e[11], e[12], bits});
        return cache_.find(cp, out);
      }
    }
    cache_.put(cp, {});
    return false;
  }

 private:
  GlyphCache<128> cache_;
  uint32_t length_, count_, index_, base_;
  uint8_t size_;
};
