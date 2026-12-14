#include "controller.h"

#include <algorithm>

#include "app/app.h"
#include "core/settings.h"
#include "library.h"
#include "text/font.h"
#include "ui/reader_layout.h"
#include "voice/tts.h"

namespace reader {

static runtime::Progress pending;
static bool s_fontApplied = false;
static int savedChapter = -2;

bool applyFont() {
  flushProgress();
  Settings &s = settings();
  static bool scanned = false;
  if (!scanned) { fontScan(); scanned = true; }
  String path;
  if (s.fontFamily.length()) {
    auto fams = fontFamilies();
    if (std::find(fams.begin(), fams.end(), s.fontFamily) == fams.end()) {
      auto onboard = boardFont();
      s.fontFamily = onboard ? String(onboard->family) : fams.empty() ? String("") : fams.front();
    }
  }
  if (s.fontFamily.length()) {
    // 没有这个字号就用最接近的
    auto sizes = fontSizes(s.fontFamily);
    if (sizes.empty()) return false;
    int best = sizes.front();
    for (int z : sizes)
      if (abs(z - s.fontSize) < abs(best - s.fontSize)) best = z;
    s.fontSize = best;
    path = fontFindPath(s.fontFamily, best);
  }
  s_fontApplied = true;
  if (gfx::bodyLoad(path)) return true;
  auto onboard = boardFont();
  if (!gfx::bodyIsEfnt() && onboard && path != onboard->path && gfx::bodyLoad(onboard->path)) {
    s.fontFamily = onboard->family;
    s.fontSize = onboard->size;
    return true;
  }
  // 换不成（多半是 PSRAM 不够：大书 + 大字号）：正文还用原来那个字库，设置也改回去，不要悄悄退回系统点阵
  if (gfx::bodyIsEfnt()) {
    for (auto &f : fontFiles())
      if (f.path == gfx::bodyPath()) { s.fontFamily = f.family; s.fontSize = f.size; }
  } else if (!path.length()) {
    s.fontFamily = "";
  }
  return false;
}

Layout layout() {
  const auto g = ui::readerGeometry();
  Layout L;
  L.maxWidth = g.W - 2 * g.mx;
  L.linesPerPage = g.lines;
  L.indentWidth = 2 * gfx::bodySize();
  L.adv = gfx::bodyAdvance;
  L.widths = gfx::bodyAdvances();
  // 字库指纹：字号一样、字体不同，字宽也不同，分页要重排（分页表缓存也按它区分）
  String fp = gfx::bodyPath() + "#" + String(gfx::bodySize());
  uint32_t h = 2166136261u;
  for (size_t i = 0; i < fp.length(); i++) h = (h ^ (uint8_t)fp[i]) * 16777619u;
  L.fontId = h;
  return L;
}

// 导入、排版要几秒：在当前画面中间报进度
static void showProgress(const char *what, int pct) {
  char b[48];
  snprintf(b, sizeof(b), "%s %d%%", what, pct);
  app::busy(b);
}

bool ensureLayout(bool showBusy) {
  if (!bookIsOpen()) return false;
  Layout L = layout();
  if (bookPaginatedWith(L)) return true;
  // 只有实际重新分页超过两秒才刷进度，切回已缓存的字号直接显示正文。
  bookSetProgress(showBusy ? showProgress : nullptr);
  bookPaginate(L, bookReadingPosition());
  bookSetProgress(showProgress);
  return bookPaginatedWith(L);
}

void ensureOpen() {
  bookSetProgress(showProgress);
  if (!s_fontApplied) applyFont();
  if (bookIsOpen()) return;
  String last = libraryLastPath();
  const Layout l = layout();
  if (!bookOpen(last, l)) {
    bookOpen(BUILTIN_PATH, l);
  }
  savedChapter = -2;
}

bool openBook(const String &path) {
  if (!tts::stop()) return false;
  flushProgress();
  bookSetProgress(showProgress);
  if (!s_fontApplied) applyFont();
  if (!bookOpen(path, layout())) return false;
  savedChapter = -2;  // 删书后同一路径可能已放入另一本书
  librarySetLast(path);
  ensureLayout();
  return true;
}

String openError() { return tts::active() ? tts::lastError() : bookError(); }

int clearCache() {
  if (!tts::stop()) return -1;
  flushProgress();
  int count = bookCacheClear();
  if (count < 0 || !bookIsOpen() || bookPath() == BUILTIN_PATH) return count;
  app::busy("正在重新导入…");
  return openBook(bookPath()) && bookPageCount() ? count : -1;
}

bool describeBook(const BookSelection &target, BookDetails &info) {
  // 从桌面直接进书库时可能还没加载正文字体，不能用界面字宽计算页数。
  if (!s_fontApplied) applyFont();
  bookSetProgress(showProgress);
  if (target.current && !ensureLayout()) return false;
  return bookDescribe(target, layout(), info);
}

void flushProgress(bool force) {
  if (pending.dirty && (force || pending.due(millis()))) saveProgress();
}

void saveProgress() {
  pending.clear();
  if (!bookIsOpen() || !bookPageCount()) return;
  progressSave(bookPath(), bookReadingPosition(), bookPermille());
  // 章节变了才记（桌面上显示"在读 第几章"），NVS 少写
  int ci = bookChapterAt(bookOffset());
  if (ci != savedChapter && libraryLastPath() == bookPath()) {
    savedChapter = ci;
    librarySetChapter(ci >= 0 ? bookChapterTitle(ci) : String(""));
  }
}

void gotoOffset(uint32_t off) {
  if (!tts::stop() || !ensureLayout()) return;
  bookSetPage(bookPageOf(off));
  pending.mark(millis());
  app::invalidate(Refresh::Partial);
}

void turn(int d) {
  if (!bookPageCount()) { app::invalidate(); return; }  // 上次排版失败，重新读卡
  int before = bookPage();
  bookSetPage(before + d);
  if (bookPage() == before) {
    app::toast(d > 0 ? "已经是最后一页" : "已经是第一页", "", 1000);
    return;
  }
  pending.mark(millis());
  app::invalidate(Refresh::Partial);
}

void nextChapter() {
  const auto &ch = bookChapters();
  int i = bookChapterAt(bookOffset());
  if (i + 1 < (int)ch.size()) gotoOffset(ch[i + 1].off);
  else app::toast("已经是最后一章", "", 1000);
}

// 不在本章开头：回到本章开头；已经在开头：上一章
void prevChapter() {
  const auto &ch = bookChapters();
  int i = bookChapterAt(bookOffset());
  if (i < 0) { gotoOffset(0); return; }
  if (bookPage() > bookPageOf(ch[i].off)) gotoOffset(ch[i].off);
  else if (i > 0) gotoOffset(ch[i - 1].off);
  else gotoOffset(0);
}

}  // namespace reader
