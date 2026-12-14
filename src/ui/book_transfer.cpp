#include "book_transfer.h"

#include "app/app.h"
#include "gfx.h"
#include "transfer_progress.h"

namespace bookTransfer {
namespace {
String title, errorText;
bool receiving = false, wifi = false, saved = false;
uint32_t sizeBytes = 0, receivedBytes = 0, version = 0;
transfer::Cadence cadence{};
View *owner = nullptr;
uint32_t shownAt = 0;
bool drawn = false;

String amount(uint32_t bytes) {
  if (bytes < 1024) return String(bytes) + " B";
  if (bytes < 1048576) return String(bytes / 1024) + " KB";
  return String(bytes / 1048576.0, 1) + " MB";
}

void draw(bool done) {
  auto &d = gfx::d();
  const auto P = gfx::px;
  const int w = min(gfx::W() - P(28), P(305)), h = P(124);
  const int x = (gfx::W() - w) / 2, y = (gfx::H() - h) / 2;
  const int left = x + P(17), right = x + w - P(14), width = right - left;
  // 与书库相同的黑色书脊，固定边界让下一帧只改变数字和进度条。
  d.fillRect(x - P(4), y - P(4), w + P(8), h + P(8), EPD_WHITE);
  d.fillRect(x, y, w, h, EPD_BLACK);
  d.fillRect(x + P(5), y + P(1), w - P(6), h - P(2), EPD_WHITE);
  const int labelY = y + P(29);
  const bool failed = done && !saved;
  const int pct = done ? (saved ? 100 : -1) : transfer::percent(receivedBytes, sizeBytes);
  gfx::textBold(left, labelY, failed ? "传书失败" : done ? "传书完成" : "正在传书");
  const String channel = wifi ? "Wi-Fi" : "USB";
  if (pct >= 0) gfx::textRight(right, labelY, String(pct) + "%", Font::Num);
  else gfx::textRight(right, labelY, channel, Font::Small);
  gfx::text(left, y + P(56), gfx::fit(title, Font::Ui, width));
  const int barY = y + P(72);
  if (pct >= 0) {
    const int barH = P(7), fill = (width - 4) * pct / 100;
    d.drawRect(left, barY, width, barH, EPD_BLACK);
    if (fill) d.fillRect(left + 2, barY + 2, fill, barH - 4, EPD_BLACK);
  } else {
    gfx::dottedHLine(left, barY + P(3), width, P(2));
  }
  const int base = y + P(104);
  if (failed) {
    gfx::text(left, base, gfx::fit(errorText, Font::Small, width), Font::Small);
  } else {
    const String info = done ? "已存入书库" : pct < 0 ? "已接收" : channel;
    String bytes = amount(receivedBytes);
    if (!done && pct >= 0) bytes += " / " + amount(sizeBytes);
    gfx::text(left, base, info, Font::Small);
    gfx::textRight(right, base, gfx::fit(bytes, Font::Small, width - gfx::textW(info, Font::Small) - P(6)), Font::Small);
  }
}
}  // namespace

void begin(const String &path, uint32_t total, bool wireless) {
  String name = path.substring(path.lastIndexOf('/') + 1);
  int dot = name.lastIndexOf('.');
  if (dot <= 0) return;
  const String ext = name.substring(dot);
  if (!ext.equalsIgnoreCase(".txt") && !ext.equalsIgnoreCase(".epub")) return;
  title = name.substring(0, dot);
  wifi = wireless;
  sizeBytes = total;
  receivedBytes = 0;
  owner = nullptr;
  receiving = true;
  cadence = {millis(), 0};
}

void progress(uint32_t bytes) {
  if (!receiving) return;
  receivedBytes = bytes;
  if (bytes > sizeBytes) sizeBytes = 0;
  if (!cadence.due(millis(), bytes, sizeBytes)) return;
  app::markActivity();
  app::uploadFrame([] { draw(false); });
}

void finish(bool success, const String &why) {
  if (!receiving) return;
  app::finishUploadFrame();
  receiving = false;
  saved = success;
  if (saved) {
    ++version;
    errorText = "";
  } else if (why == "CRC 不对") {
    errorText = "文件校验失败，请重新传书";
  } else if (why == "接收超时" || why == "传输中断" || !why.length()) {
    errorText = "连接已中断，请重新传书";
  } else {
    errorText = why;
  }
  owner = app::top();
  drawn = false;
  shownAt = 0;
  app::markActivity();
  app::invalidate();
}

// 结果覆盖在原界面上，不压栈，也不拦截下一次浏览器上传。
void drawResult() {
  if (!owner || owner != app::top()) return;
  draw(true);
  drawn = true;
}

void tick() {
  if (!owner) return;
  if (owner != app::top()) { owner = nullptr; return; }
  if (!drawn) return;
  if (!shownAt) shownAt = millis();
  if (millis() - shownAt >= (saved ? 1800u : 3500u)) {
    owner = nullptr;
    app::invalidate();
  }
}
uint32_t revision() { return version; }
}  // namespace bookTransfer
