#pragma once
#include "Arduino.h"

struct File {
  std::string *data = nullptr;
  size_t pos = 0;
  explicit operator bool() const { return data; }
  bool isDirectory() const { return false; }
  size_t size() const { return data->size(); }
  uint32_t getLastWrite() const { return 12345; }
  bool seek(size_t n) { pos = n; return pos <= size(); }
  size_t read(uint8_t *buf, size_t n) {
    n = data->copy((char *)buf, n, pos);
    pos += n;
    return n;
  }
  size_t write(const uint8_t *buf, size_t n) { data->append((const char *)buf, n); return n; }
  void close() { data = nullptr; }
};

constexpr bool FILE_WRITE = true;
inline struct MemoryCard {
  std::map<String, std::string> files;
  bool mounted = true, readonly = false;
  bool mkdir(const String &) { return mounted && !readonly; }
  File open(const String &path, bool write = false) {
    if (!mounted || (write ? readonly : !files.count(path))) return {};
    if (write) files[path].clear();
    return {&files.at(path)};
  }
  bool remove(const String &path) { return mounted && !readonly && files.erase(path); }
  bool rename(const String &from, const String &to) {
    if (!mounted || readonly || files.count(to) || !files.count(from)) return false;
    files[to] = files.at(from);
    return files.erase(from);
  }
} SD_MMC;

struct SdSession {
  bool ok;
  explicit SdSession(bool required = true) : ok(!required || SD_MMC.mounted) {}
};
struct DirEntry { String path, name; uint32_t size; bool dir; };
inline std::vector<DirEntry> sdList(const char *dir, size_t limit) {
  std::vector<DirEntry> out;
  String prefix = dir;
  if (prefix != "/") prefix += "/";
  for (auto &[path, data] : SD_MMC.files) {
    if (!path.startsWith(prefix) || out.size() >= limit) continue;
    String name = path.substring(prefix.length());
    if (name.find('/') == String::npos) out.push_back({path, name, uint32_t(data.size()), false});
  }
  return out;
}
inline uint8_t *sdReadAll(const String &path, uint32_t &n, uint32_t limit) {
  File file = SD_MMC.open(path);
  if (!file || file.size() > limit) return nullptr;
  n = file.size();
  auto result = (uint8_t *)malloc(n);
  file.read(result, n);
  return result;
}
