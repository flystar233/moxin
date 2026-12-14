#pragma once
// 卡上缓存的命名、读写与清理。只操作指定的书，不依赖当前阅读状态。
#include "book_io.h"
#include "cache_format.h"
#include "library.h"

namespace bookcache {

constexpr const char *CACHE_DIR = "/.reader";
constexpr uint32_t CACHE_KEEP = 30;           // 卡上最多留几本书的缓存

inline String baseFor(const String &path) {
  uint64_t h = 1469598103934665603ull;  // FNV-1a 64
  for (size_t i = 0; i < path.length(); i++) h = (h ^ (uint8_t)path[i]) * 1099511628211ull;
  char b[40];
  snprintf(b, sizeof(b), "%s/%08lx%08lx", CACHE_DIR, (unsigned long)(h >> 32), (unsigned long)(uint32_t)h);
  return b;
}

inline bool writeFile(const String &path, const std::string &data) {
  File f = SD_MMC.open(path, FILE_WRITE);
  if (!f) return false;
  bool ok = f.write((const uint8_t *)data.data(), data.size()) == data.size();
  f.close();
  return ok;
}

inline bool saveMeta(const String &base, const String &path, const BookStamp &st, const BookMeta &m) {
  Out out;
  writeMeta(out, path.c_str(), st, m);
  return writeFile(base + ".bkm", out.s);
}

inline bool loadMeta(const String &base, const String &path, const BookStamp &st, BookMeta &m) {
  uint32_t len = 0;
  uint8_t *buf = sdReadAll(base + ".bkm", len, 8 * 1024 * 1024);
  if (!buf) return false;
  In in(buf, buf + len);
  bool ok = readMeta(in, path.c_str(), st, m);
  free(buf);
  if (!ok) return false;
  File text = SD_MMC.open(base + ".txt");
  return text && text.size() == m.len;
}

inline String pagesPath(const String &base, const Layout &L) {
  char b[16];
  snprintf(b, sizeof(b), "-%08lx.pg", (unsigned long)L.signature());
  return base + b;
}

inline bool loadPages(const String &base, uint32_t textLen, const Layout &L, std::vector<uint32_t> &pages) {
  uint32_t len = 0;
  uint8_t *buf = sdReadAll(pagesPath(base, L), len, 4 * 1024 * 1024);
  if (!buf) return false;
  In in(buf, buf + len);
  bool ok = readPages(in, textLen, L, pages);
  free(buf);
  return ok;
}

// 页表已经连续存放在内存，直接写入，避免额外复制整张表。
inline void savePages(const String &base, uint32_t textLen, const Layout &L, const std::vector<uint32_t> &pages) {
  const uint32_t header[] = {PAGES_MAGIC, textLen, L.signature(), (uint32_t)pages.size()};
  const size_t bytes = pages.size() * sizeof(uint32_t);
  File f = SD_MMC.open(pagesPath(base, L), FILE_WRITE);
  if (!f || f.write((const uint8_t *)header, sizeof(header)) != sizeof(header) ||
      f.write((const uint8_t *)pages.data(), bytes) != bytes)
    Serial.println("[书] 分页表存不进卡");
}

// 只识别固件生成的文件名。清空缓存和按书删除遵循同一规则。
inline bool cacheFile(const String &name) {
  if (name.length() != 20 && name.length() != 28) return false;
  for (int i = 0; i < 16; ++i)
    if (!isxdigit((unsigned char)name[i])) return false;
  if (name.length() == 20) return name.endsWith(".txt") || name.endsWith(".bkm") || name.endsWith(".tmp");
  if (name[16] != '-' || !name.endsWith(".pg")) return false;
  for (int i = 17; i < 25; ++i)
    if (!isxdigit((unsigned char)name[i])) return false;
  return true;
}

inline bool removeBook(const String &base) {
  bool ok = true;
  String name = base.substring(base.lastIndexOf('/') + 1);
  if (name.length() != 16) return false;
  for (auto &e : sdList(CACHE_DIR, 2000)) {
    if (!e.dir && e.name.startsWith(name) && cacheFile(e.name) && !SD_MMC.remove(e.path)) ok = false;
  }
  return ok;
}

// 缓存太多了：按最近打开的顺序，删掉最久没读的书的缓存
inline void trim(const String &activeBase) {
  std::vector<std::pair<uint32_t, String>> books;  // (最近打开的序号, base)
  for (auto &e : sdList(CACHE_DIR, 2000)) {
    if (e.dir || !e.name.endsWith(".bkm") || !cacheFile(e.name)) continue;
    File f = SD_MMC.open(e.path);
    uint8_t head[600];
    int r = f ? f.read(head, sizeof(head)) : 0;
    if (f) f.close();
    In in(head, head + (r > 0 ? r : 0));
    BookStamp st;
    std::string src;
    uint32_t seq = readSource(in, st, src) ? libraryRecentSeq(src.c_str()) : 0;
    books.push_back({seq, e.path.substring(0, e.path.length() - 4)});
  }
  if (books.size() <= CACHE_KEEP) return;
  std::sort(books.begin(), books.end(), [](const std::pair<uint32_t, String> &a, const std::pair<uint32_t, String> &b) { return a.first < b.first; });
  for (size_t i = 0; i + CACHE_KEEP < books.size(); i++) {
    if (books[i].second == activeBase) continue;
    Serial.printf("[书] 缓存太多，删掉 %s\n", books[i].second.c_str());
    removeBook(books[i].second);
  }
}

inline int clear(String &error) {
  SdSession sd;
  if (!sd.ok) { error = "无法读取 TF 卡"; return -1; }
  int n = 0;
  for (auto &e : sdList(CACHE_DIR, 2000)) {
    if (e.dir || !cacheFile(e.name)) continue;
    if (!SD_MMC.remove(e.path)) { error = "无法删除缓存文件"; return -1; }
    ++n;
  }
  return n;
}

inline uint32_t characterCount(const String &base, BookMeta &meta) {
  if (meta.characters != UINT32_MAX) return meta.characters;
  // 旧版缓存没有字数。仅在查看信息时顺读一次，不能挪动阅读或朗读窗口。
  SdSession sd;
  if (!sd.ok) return UINT32_MAX;
  File f = SD_MMC.open(base + ".txt");
  if (!f || f.size() != meta.len) return UINT32_MAX;
  bookio::CpuBoost boost;
  std::vector<char> buf(8192);
  uint32_t count = 0, pos = 0, rest = 0;
  while (pos < meta.len) {
    uint32_t n = std::min<uint32_t>(buf.size() - rest, meta.len - pos);
    if (f.read((uint8_t *)buf.data() + rest, n) != n) return UINT32_MAX;
    pos += n;
    n += rest;
    uint32_t end = n;
    if (pos < meta.len) {
      // 将最后一个字符留给下一段，避免截断多字节字符。
      --end;
      while (end && (buf[end] & 0xC0) == 0x80) --end;
      if (!end) return UINT32_MAX;
    }
    count += countCharacters(buf.data(), end);
    rest = n - end;
    if (rest) memmove(buf.data(), buf.data() + end, rest);
  }
  meta.characters = count;
  return count;
}

}  // namespace bookcache
