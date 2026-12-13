#include "storage.h"

#include "config.h"
#include "core/runtime.h"
#include "power.h"

static int s_refs = 0;
static bool s_lastOk = false;

// 日志跟卡走。只处理本设备已登记的覆盖操作，不扫描或清理用户的备份。
static const char *const JOURNAL = "/.moxin-upload-v1";

static bool recoverUpload() {
  if (!SD_MMC.exists(JOURNAL)) return true;
  File f = SD_MMC.open(JOURNAL);
  if (!f || f.size() > 1024) return false;
  String record = f.readString();
  f.close();
  if (!record.startsWith("MX1:/") || !record.endsWith("\n") || record.indexOf("..") >= 0) return false;
  String path = record.substring(4, record.length() - 1);
  if (!runtime::recoverFile(SD_MMC, path)) return false;
  return SD_MMC.remove(JOURNAL);
}

bool sdCommitUpload(const String &path, uint32_t expected) {
  if (!expected || path.indexOf("..") >= 0 || path.indexOf('\n') >= 0 ||
      path.length() > 1000 || path.equalsIgnoreCase(JOURNAL) || !recoverUpload()) return false;
  File tmp = SD_MMC.open(path + ".part");
  if (!tmp || tmp.size() != expected) return false;
  tmp.close();
  if (!SD_MMC.exists(path)) return runtime::replaceFile(SD_MMC, path);
  File old = SD_MMC.open(path);
  if (!old || old.isDirectory() || SD_MMC.exists(path + ".mx-old")) return false;
  old.close();
  String data = "MX1:" + path + "\n";
  File journal = SD_MMC.open(JOURNAL, FILE_WRITE);
  if (!journal) return false;
  bool written = journal.print(data) == data.length();
  journal.close();
  File check = SD_MMC.open(JOURNAL);
  bool ready = written && check && check.readString() == data;
  check.close();
  if (!ready) { SD_MMC.remove(JOURNAL); return false; }
  bool ok = runtime::replaceFile(SD_MMC, path);
  if (!SD_MMC.exists(path + ".mx-old") && SD_MMC.exists(path)) SD_MMC.remove(JOURNAL);
  return ok;
}

bool sdMount() {
  if (s_refs > 0) { s_refs++; return true; }
  sdPower(true);
  SD_MMC.setPins(PIN_SD_CLK, PIN_SD_CMD, PIN_SD_D0);
  // 先试 40MHz（读书、读字库快一倍），不行再退回 20MHz
  static int s_freq = SDMMC_FREQ_HIGHSPEED;
  s_lastOk = SD_MMC.begin("/sdcard", true, false, s_freq);
  if (!s_lastOk && s_freq != SDMMC_FREQ_DEFAULT) {
    SD_MMC.end();
    s_freq = SDMMC_FREQ_DEFAULT;
    s_lastOk = SD_MMC.begin("/sdcard", true, false, s_freq);
    Serial.println("[卡] 40MHz 挂不上，改用 20MHz");
  }
  if (!s_lastOk) {
    SD_MMC.end();
    for (int p : {PIN_SD_CLK, PIN_SD_CMD, PIN_SD_D0}) { pinMode(p, OUTPUT); digitalWrite(p, LOW); }
    sdPower(false);
    return false;
  }
  if (!recoverUpload()) Serial.println("[卡] 覆盖日志待恢复，暂缓新上传");
  s_refs = 1;
  return true;
}

void sdUnmount() {
  if (s_refs <= 0) return;
  if (--s_refs > 0) return;
  SD_MMC.end();
  // 先把 CLK、CMD、D0 拉低再关卡电源，免得从信号线反灌给卡
  for (int p : {PIN_SD_CLK, PIN_SD_CMD, PIN_SD_D0}) { pinMode(p, OUTPUT); digitalWrite(p, LOW); }
  sdPower(false);
}

bool sdLastMountOk() { return s_lastOk; }

std::vector<DirEntry> sdList(const char *dir, size_t maxEntries) {
  std::vector<DirEntry> out;
  File d = SD_MMC.open(dir);
  if (!d || !d.isDirectory()) return out;
  String base = dir;
  if (!base.endsWith("/")) base += "/";
  for (File f = d.openNextFile(); f && out.size() < maxEntries; f = d.openNextFile()) {
    String n = f.name();
    int slash = n.lastIndexOf('/');
    if (slash >= 0) n = n.substring(slash + 1);
    out.push_back({base + n, n, (uint32_t)f.size(), f.isDirectory()});
  }
  return out;
}

bool sdReadInto(const String &path, uint8_t *buf, uint32_t cap, uint32_t &len) {
  len = 0;
  File f = SD_MMC.open(path);
  if (!f) return false;
  uint32_t size = f.size();
  if (size > cap) return false;
  uint32_t got = 0;
  while (got < size) {
    int r = f.read(buf + got, min<uint32_t>(32768, size - got));
    if (r <= 0) break;
    got += r;
  }
  len = got;
  return got == size;
}

uint8_t *sdReadAll(const String &path, uint32_t &len, uint32_t maxBytes) {
  len = 0;
  File f = SD_MMC.open(path);
  if (!f) return nullptr;
  uint32_t size = f.size();
  if (size > maxBytes) return nullptr;
  uint8_t *buf = (uint8_t *)ps_malloc(size + 1);
  if (!buf) return nullptr;
  uint32_t got = 0;
  while (got < size) {
    int r = f.read(buf + got, min<uint32_t>(32768, size - got));
    if (r <= 0) break;
    got += r;
  }
  if (got != size) { free(buf); return nullptr; }
  buf[got] = 0;
  len = got;
  return buf;
}
