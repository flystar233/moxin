#pragma once
// TF 卡上的 BKM2 目录和 BKP1 分页表。只负责格式和边界校验，不挂载卡、不改变在读书。
#include <string.h>

#include "text_types.h"

namespace bookcache {

static const uint32_t META_MAGIC = 0x324D4B42;   // "BKM2"
static const uint32_t PAGES_MAGIC = 0x31504B42;  // "BKP1"
static const uint32_t IMPORT_VERSION = 1;        // 导入规则变了就加一，旧缓存自动重建

struct Out {
  std::string s;
  void u8(uint8_t v) { s.push_back((char)v); }
  void u16(uint16_t v) { s.append((const char *)&v, 2); }
  void u32(uint32_t v) { s.append((const char *)&v, 4); }
  void str(const std::string &v) { u32(v.size()); s.append(v); }
};
struct In {
  const uint8_t *p, *e;
  bool ok = true;
  In(const uint8_t *begin, const uint8_t *end) : p(begin), e(end) {}
  size_t remaining() const { return e - p; }
  bool need(size_t n) { if (remaining() < n) ok = false; return ok; }
  uint8_t u8() { if (!need(1)) return 0; return *p++; }
  uint16_t u16() { uint16_t v = 0; if (need(2)) { memcpy(&v, p, 2); p += 2; } return v; }
  uint32_t u32() { uint32_t v = 0; if (need(4)) { memcpy(&v, p, 4); p += 4; } return v; }
  std::string str() {
    uint32_t n = u32();
    if (!need(n)) return "";
    std::string v((const char *)p, n);
    p += n;
    return v;
  }
};

inline void writeMeta(Out &o, const char *path, const BookStamp &st, const BookMeta &m) {
  o.u32(META_MAGIC);
  o.u32(IMPORT_VERSION);
  o.u32(st.size);
  o.u32(st.time);
  o.u32(st.hash);
  o.str(path);  // 原文件路径放前面：清缓存时只读开头就知道是哪本书
  o.u32(m.len);
  o.u8(m.tocFromBook);
  o.str(m.title);
  o.str(m.author);
  o.str(m.info);
  o.u32(m.ch.size());
  for (auto &c : m.ch) { o.u32(c.off); o.u32(c.tOff); o.u16(c.tLen); }
  o.str(m.titles);
  o.u32(m.heads.size());
  for (uint32_t h : m.heads) o.u32(h);
  o.u32(m.characters);  // 追加到旧格式尾部，保留已有正文、目录和各字号的分页表
}

// 清理旧缓存只读到路径为止。
inline bool readSource(In &in, BookStamp &st, std::string &path) {
  if (in.u32() != META_MAGIC || in.u32() != IMPORT_VERSION) return false;
  st.size = in.u32();
  st.time = in.u32();
  st.hash = in.u32();
  path = in.str();
  return in.ok && !path.empty();
}

inline bool readMeta(In &in, const char *path, const BookStamp &st, BookMeta &m) {
  BookStamp stored;
  std::string source;
  if (!readSource(in, stored, source) || !(stored == st) || source != path) return false;

  m.clear();
  m.len = in.u32();
  m.tocFromBook = in.u8();
  m.title = in.str();
  m.author = in.str();
  m.info = in.str();
  uint32_t n = in.u32();
  // 先按剩余字节计算上限，避免 32 位平台上 n * 10 溢出。
  if (!in.ok || !m.len || n > in.remaining() / 10 || n > m.len) return false;
  m.ch.resize(n);
  for (auto &c : m.ch) {
    c.off = in.u32();
    c.tOff = in.u32();
    c.tLen = in.u16();
  }
  m.titles = in.str();
  for (size_t i = 0; i < m.ch.size(); ++i) {
    const Chapter &c = m.ch[i];
    if (c.off >= m.len || (i && m.ch[i - 1].off >= c.off)) return false;
    if (c.tOff > m.titles.size() || c.tLen > m.titles.size() - c.tOff) return false;
  }
  n = in.u32();
  if (!in.ok || n > in.remaining() / 4 || n > m.len) return false;
  m.heads.resize(n);
  for (size_t i = 0; i < n; ++i) {
    m.heads[i] = in.u32();
    if (m.heads[i] >= m.len || (i && m.heads[i - 1] >= m.heads[i])) return false;
  }
  // 兼容末尾没有字数的旧缓存。
  m.characters = in.remaining() ? in.u32() : UINT32_MAX;
  return in.ok && !in.remaining() && (m.characters == UINT32_MAX || m.characters <= m.len);
}

inline bool readPages(In &in, uint32_t textLen, const Layout &layout, std::vector<uint32_t> &pages) {
  if (in.u32() != PAGES_MAGIC || in.u32() != textLen || in.u32() != layout.signature()) return false;
  uint32_t n = in.u32();
  if (!in.ok || !n || n > textLen || n != in.remaining() / 4 || in.remaining() % 4) return false;
  // 页首需要严格递增。验证完再分配，失败时调用方可以直接重新分页。
  const uint8_t *data = in.p;
  uint32_t prev = 0;
  for (uint32_t i = 0; i < n; ++i) {
    uint32_t off = in.u32();
    if (off >= textLen || (i ? off <= prev : off != 0)) return false;
    prev = off;
  }
  pages.resize(n);
  memcpy(pages.data(), data, n * sizeof(uint32_t));
  return true;
}

}  // namespace bookcache
