#include "font.h"
#include "board_glyph.h"
#include <new>

#include <SPIFFS.h>
#include <esp_partition.h>
#include "board/storage.h"
#include "config.h"

// 仅在明确安装时初始化全空分区，保留已有文件系统或无法识别的内容。
bool mountFontFS(bool install) {
  static bool mounted = false;
  if (mounted) return true;
  auto part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_SPIFFS, "spiffs");
  if (!part || part->size != 0x360000) return false;
  if (SPIFFS.begin(false, "/spiffs", 3, "spiffs")) return mounted = true;
  if (!install) return false;
  uint32_t buf[256];
  for (size_t off = 0; off < part->size; off += sizeof(buf)) {
    if (esp_partition_read(part, off, buf, sizeof(buf)) != ESP_OK) return false;
    for (auto word : buf) if (word != UINT32_MAX) {
      Serial.println("[字库] 分区已有数据，保留原状");
      return false;
    }
  }
  mounted = SPIFFS.begin(true, "/spiffs", 3, "spiffs");
  return mounted;
}

static const BoardFontSpec current = {"/wenkai28-v1.efnt", "flash:/wenkai28-v1.efnt", "board28", "/fonts/wenkai_28.efnt", 28};
static const BoardFontSpec legacy = {"/wenkai24-v1.efnt", "flash:/wenkai24-v1.efnt", "board24", "/fonts/wenkai_24.efnt", 24};
static const BoardFontSpec *s_spec = nullptr;

const BoardFontSpec *boardFont() {
  if (!s_spec && mountFontFS()) {
    if (SPIFFS.exists(current.file)) s_spec = &current;
    else if (SPIFFS.exists(legacy.file)) s_spec = &legacy;
  }
  return s_spec;
}

static bool s_boardUnavailable = false;
RTC_DATA_ATTR static GlyphCache<32> r_recentGlyphs;
RTC_DATA_ATTR static uint8_t r_fontSize;
static File s_file;
static uint8_t *s_index = nullptr;
static BoardGlyphs *s_cache = nullptr;

static void resetBoardCache() {
  s_file.close();
  free(s_index);
  s_index = nullptr;
  free(s_cache);
  s_cache = nullptr;
  s_spec = nullptr;
  r_recentGlyphs.clear();
  r_fontSize = 0;
  s_boardUnavailable = false;
}

int boardGlyph(uint32_t cp, Glyph &g) {
  if (r_recentGlyphs.find(cp, g)) return r_fontSize;
  if (s_boardUnavailable) return 0;
  if (!s_cache) {
    s_boardUnavailable = true;
    auto spec = boardFont();
    if (!spec) return 0;
    s_file = SPIFFS.open(spec->file, FILE_READ);
    uint8_t header[32];
    void *mem = ps_malloc(sizeof(BoardGlyphs));
    if (!mem || !s_file || s_file.read(header, sizeof(header)) != sizeof(header)) {
      s_file.close();
      free(mem);
      return 0;
    }
    s_cache = new (mem) BoardGlyphs;
    if (!s_cache->begin(header, s_file.size()) || s_cache->size() != spec->size) {
      resetBoardCache();
      s_boardUnavailable = true;
      return 0;
    }
    r_fontSize = spec->size;
    // 一次顺序读取索引，每个新字只需定位一次位图。
    uint32_t n = s_cache->indexBytes();
    if (n <= 512 * 1024) s_index = static_cast<uint8_t *>(ps_malloc(n));
    if (s_index && (!s_file.seek(s_cache->indexOffset()) || s_file.read(s_index, n) != n)) {
      free(s_index);
      s_index = nullptr;
    }
    s_boardUnavailable = false;
  }
  bool found = s_cache->lookup(cp, g, [](uint32_t pos, uint8_t *buf, uint32_t n) {
    return s_file.seek(pos) && s_file.read(buf, n) == n;
  }, s_index);
  if (found) r_recentGlyphs.put(cp, g);
  return found ? r_fontSize : 0;
}

bool checkBoardFont() {
  auto spec = boardFont();
  EFont test;
  bool ok = spec && test.load(spec->path) && test.size() == spec->size && test.advance(0x4e2d) > 0;
  test.unload();
  if (ok) s_boardUnavailable = false;
  return ok;
}

// 只替换旧版文楷。TF 卡上必须仍有和旧文件逐字节一致的恢复副本。
static bool matchesBackup() {
  File old = SPIFFS.open(legacy.file);
  File backup = SD_MMC.open(legacy.source);
  if (!old || !backup || !old.size() || old.size() != backup.size()) return false;
  uint8_t a[1024], b[1024];
  for (size_t left = old.size(); left;) {
    size_t n = min(left, sizeof(a));
    if (old.read(a, n) != n || backup.read(b, n) != n || memcmp(a, b, n)) return false;
    left -= n;
  }
  return true;
}

static bool writeVerified(const BoardFontSpec &spec, const uint8_t *data, uint32_t size) {
  const char *tmp = "/wenkai28-v1.tmp";
  File f = SPIFFS.open(tmp, FILE_WRITE);
  bool ok = !!f;
  for (uint32_t pos = 0; ok && pos < size;) {
    uint32_t n = min<uint32_t>(16384, size - pos);
    ok = f.write(data + pos, n) == n;
    pos += n;
    if (!(pos % (512 * 1024))) Serial.printf("[字库] 已写入 %u KiB\n", pos / 1024);
    delay(1);
  }
  f.close();
  if (ok) {
    f = SPIFFS.open(tmp);
    ok = f && f.size() == size;
    uint8_t block[1024];
    for (uint32_t off = 0; ok && off < size; off += sizeof(block)) {
      size_t n = min<size_t>(sizeof(block), size - off);
      ok = f.read(block, n) == n && memcmp(block, data + off, n) == 0;
    }
    f.close();
  }
  if (!ok || !SPIFFS.rename(tmp, spec.file)) {
    SPIFFS.remove(tmp);
    return false;
  }
  Serial.printf("[字库] %s 逐字节回读通过，%u 字节\n", spec.file, size);
  return true;
}

static bool installFromCard() {
  SdSession sd;
  if (!sd.ok) return false;
  uint32_t size = 0;
  uint8_t *data = sdReadAll(current.source, size, BODY_FONT_ARENA);
  if (!data) return false;
  EFont font;
  Glyph glyph;
  bool ok = validBoardData(data, size) && font.loadMem(data, size) && font.size() == current.size && font.glyph(0x4e2d, glyph);
  font.unload();
  if (!ok || !mountFontFS(true)) { free(data); return false; }
  resetBoardCache();
  bool replace = SPIFFS.exists(legacy.file);
  size_t used = SPIFFS.usedBytes(), total = SPIFFS.totalBytes();
  Serial.printf("[字库] SPIFFS 已用 %u / %u，新文件 %u 字节\n", (unsigned)used, (unsigned)total, size);
  if (replace) {
    if (!matchesBackup()) {
      Serial.println("[字库] TF 卡缺少一致的 24 号备份，保留原字库");
      free(data);
      return false;
    }
    Serial.println("[字库] 24 号 TF 备份逐字节比对通过");
    File old = SPIFFS.open(legacy.file);
    if (old && used >= old.size()) used -= old.size();
    old.close();
  }
  if (total < used + size + 65536 || (replace && !SPIFFS.remove(legacy.file))) {
    free(data);
    return false;
  }
  ok = writeVerified(current, data, size);
  free(data);
  if (!ok && replace) {
    uint8_t *restore = sdReadAll(legacy.source, size, BODY_FONT_ARENA);
    bool restored = restore && writeVerified(legacy, restore, size);
    free(restore);
    Serial.println(restored ? "[字库] 已恢复旧字库" : "[字库] 恢复失败，可从 TF 卡重新安装");
  }
  resetBoardCache();
  return ok && checkBoardFont();
}

bool installBoardFont() {
  if (boardFont() == &current) return checkBoardFont();
  uint32_t mhz = getCpuFrequencyMhz();
  setCpuFrequencyMhz(240);
  bool ok = installFromCard();
  setCpuFrequencyMhz(mhz);
  return ok;
}
