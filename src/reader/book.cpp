#include "book.h"

#include <algorithm>

#include "book_cache.h"
#include "book_io.h"
#include "config.h"
#include "guoqinlun.h"
#include "import.h"
#include "layout.h"
#include "library.h"
#include "window.h"

static String s_path, s_title, s_err, s_info;
static BookMeta s_m;
static BookStamp s_source;
static bool s_open = false, s_builtin = false;
static String s_base;            // 缓存文件的公共前缀 /.reader/<编号>（内置为空）

// 窗口：正文里阅读位置附近的一段在内存里（内置文章本来就在 flash 里，用 s_builtinSpan）
static TextWindow s_tw(ps_malloc);
static TextSpan s_builtinSpan;
static const TextSpan &curSpan() { return s_builtin ? s_builtinSpan : s_tw.span(); }

static Layout s_L{};
// 字宽表借自当前字库。换字体可能释放它，跨次绘制只保存版面和查询函数。
static void rememberLayout(const Layout &layout) {
  s_L = layout;
  s_L.widths = nullptr;
}
static std::vector<uint32_t> s_pages;  // 每页起点（字节位置）
static int s_page = 0;
// 重新排版时新页首可能早于原页首。只有主动翻页、跳转才移动阅读位置。
static uint32_t s_readingPosition = 0;

static BookProgressFn s_progress = nullptr;
void bookSetProgress(BookProgressFn fn) { s_progress = fn; }
int bookCacheClear() { return bookcache::clear(s_err); }

// 首次两秒提示，之后至少六秒且进度增加五个百分点才刷一次。
struct ProgressCtx {
  const char *what;
  uint32_t lastMs;
  int lastPct;
};
static bool onProgress(void *p, uint32_t done, uint32_t total) {
  ProgressCtx *c = (ProgressCtx *)p;
  int pct = total ? (int)((uint64_t)done * 100 / total) : 0;
  bool first = c->lastPct < 0;
  if (s_progress && pct < 99 && (first || pct >= c->lastPct + 5) &&
      millis() - c->lastMs >= (first ? 2000u : 6000u)) {
    s_progress(c->what, pct);
    c->lastMs = millis();
    c->lastPct = pct;
  }
  return true;
}

static bool fail(const char *why) {
  s_err = why;
  Serial.printf("[书] 打不开：%s\n", why);
  return false;
}

static bool isEpubPath(const String &p) {
  String l = p;
  l.toLowerCase();
  return l.endsWith(".epub");
}

static bool importBook(const String &path, File &src, const String &base, const BookStamp &st, BookMeta &m,
                       const Layout &layout, std::vector<uint32_t> &firstPages) {
  uint32_t t0 = millis();
  SD_MMC.mkdir(bookcache::CACHE_DIR);
  bookcache::removeBook(base);  // 旧的正文、分页表都作废
  String tmp = base + ".tmp";
  File o = SD_MMC.open(tmp, FILE_WRITE);
  if (!o) return fail("卡上建不了缓存文件（卡满了？）");
  bookio::FileSink sink(o);
  ProgressCtx pc{"正在导入", millis(), -1};
  std::string err;
  bool ok;
  if (isEpubPath(path)) {
    bookio::FileEpub in(src);
    ok = importEpub(in, sink, m, err, CHAPTER_MAX, onProgress, &pc);
  } else {
    bookio::FileBytes in(src);
    ImportPager pager(layout);
    ok = importTxt(in, sink, m, err, CHAPTER_MAX, onProgress, &pc, &pager);
    if (ok) firstPages.swap(pager.pages);
  }
  if (ok && !sink.flush()) {
    ok = false;
    err = "缓存正文写入不完整";
  }
  o.close();
  if (ok) {
    File check = SD_MMC.open(tmp);
    ok = check && check.size() == m.len;
    if (!ok) err = "缓存正文写入不完整";
  }
  if (!ok) {
    SD_MMC.remove(tmp);
    s_err = err.c_str();
    Serial.printf("[书] 导入失败：%s\n", err.c_str());
    return false;
  }
  if (!SD_MMC.rename(tmp, base + ".txt") || !bookcache::saveMeta(base, path, st, m)) {
    bookcache::removeBook(base);
    return fail("缓存写不进卡（卡满了？）");
  }
  Serial.printf("[书] 导入 %s：%s → %lu 字节，%u 章（%s），%lu ms\n", path.c_str(), m.info.c_str(), (unsigned long)m.len,
                (unsigned)m.ch.size(), m.tocFromBook ? "书里的目录" : "按标题认", (unsigned long)(millis() - t0));
  return true;
}

// 打开和查看详情共用导入流程。成功后仅 bookOpen 会把结果接管为在读书。
struct PreparedBook {
  BookMeta meta;
  std::vector<uint32_t> pages;
  bool cached = false;

  bool load(File &src, const String &path, const String &base, const BookStamp &stamp, const Layout &layout) {
    cached = bookcache::loadMeta(base, path, stamp, meta);
    return cached || importBook(path, src, base, stamp, meta, layout, pages);
  }
};

// =====================================================================
// 窗口
// =====================================================================
// 开书和跳转先读 256 KiB。朗读时给音频和 TLS 留出空间。
void bookSpeechMode(bool active) {
  if (s_open && !s_builtin) s_tw.limit(active ? 256u * 1024 : BOOK_WINDOW_MAX);
}

// 保证正文 [from, to) 在窗口里
static bool ensureWindow(uint32_t from, uint32_t to) {
  if (s_builtin || s_tw.covers(from, to)) return true;
  uint32_t t0 = millis();
  SdSession sd;
  if (!sd.ok) return fail("无法读取 TF 卡");
  bookio::SdText rd(s_base + ".txt");
  if (!s_tw.ensure(from, to, rd)) {
    s_err = s_tw.capacity() ? "读不了卡上的缓存" : "内存不够";
    Serial.printf("[书] 窗口取不到：%s\n", s_err.c_str());
    return false;
  }
  const TextSpan &w = s_tw.span();
  Serial.printf("[书] 窗口 %lu～%lu KB（共 %lu KB），%lu ms\n", (unsigned long)(w.base / 1024),
                (unsigned long)(w.end() / 1024), (unsigned long)(s_m.len / 1024), (unsigned long)(millis() - t0));
  return true;
}

// =====================================================================
// 打开
// =====================================================================
static void closeBook() {
  s_tw.reset(0, 0);
  s_open = s_builtin = false;
  s_err = "";
  s_pages.clear();
  s_m.clear();
  s_source = {};
  s_path = s_title = s_info = "";
  s_page = 0;
  s_readingPosition = 0;
  s_base = "";
}

static void openBuiltin() {
  closeBook();
  importMemory(GUOQINLUN_TEXT, strlen(GUOQINLUN_TEXT), s_m, CHAPTER_MAX);
  s_builtinSpan.p = GUOQINLUN_TEXT;
  s_builtinSpan.base = 0;
  s_builtinSpan.len = s_builtinSpan.total = s_m.len;
  s_path = BUILTIN_PATH;
  s_readingPosition = std::min(progressLoad(s_path), s_m.len);
  s_title = GUOQINLUN_TITLE;
  s_info = "内置文章";
  s_open = s_builtin = true;
}

bool bookOpen(const String &path, const Layout &layout) {
  if (path == BUILTIN_PATH) { openBuiltin(); return true; }
  bookio::CpuBoost boost;
  uint32_t t0 = millis();
  SdSession sd;
  if (!sd.ok) return fail("没有 TF 卡");
  File f = SD_MMC.open(path);
  if (!f || f.isDirectory()) return fail("找不到这个文件");
  if (f.size() == 0) return fail("是空文件");
  const String base = bookcache::baseFor(path);
  const BookStamp st = bookio::stampOf(f);
  PreparedBook book;
  if (!book.load(f, path, base, st, layout)) return false;
  f.close();

  closeBook();
  s_m = std::move(book.meta);
  s_source = st;
  s_base = base;
  s_path = path;
  s_title = s_m.title.length() ? String(s_m.title.c_str()) : titleFromPath(path);
  s_info = s_m.info.c_str();
  s_open = true;
  s_tw.reset(s_m.len, BOOK_WINDOW_MAX);
  s_readingPosition = std::min(progressLoad(path), s_m.len);
  if (!book.pages.empty()) {
    s_pages.swap(book.pages);
    rememberLayout(layout);
    s_page = bookPageOf(s_readingPosition);
    bookcache::savePages(s_base, s_m.len, layout, s_pages);
    Serial.printf("[书] 《%s》%d 页（导入同步分页），当前第 %d 页\n",
                  s_title.c_str(), (int)s_pages.size(), s_page + 1);
  }
  if (!book.cached) bookcache::trim(s_base);
  Serial.printf("[书] 打开 %s：%s，%lu 字节，%u 章，%s，%lu ms\n", path.c_str(), s_info.c_str(), (unsigned long)s_m.len,
                (unsigned)s_m.ch.size(), book.cached ? "用缓存" : "新导入", (unsigned long)(millis() - t0));
  return true;
}

bool bookIsOpen() { return s_open; }
String bookPath() { return s_path; }
String bookTitle() { return s_title; }
String bookError() { return s_err; }
String bookInfo() { return s_info; }
uint32_t bookSize() { return s_m.len; }
String bookAuthor() { return s_builtin ? GUOQINLUN_AUTHOR : s_m.author.c_str(); }
uint32_t bookFileSize() { return s_builtin ? s_m.len : s_source.size; }
uint32_t bookCharacterCount() { return bookcache::characterCount(s_base, s_m); }

static bool listedBook(const String &path) {
  for (const auto &book : libraryBooks())
    if (book.path == path) return true;
  return false;
}

bool bookSelect(const String &path, BookSelection &target) {
  target = BookSelection();
  target.current = s_open && path == s_path;
  if (path == BUILTIN_PATH) {
    target.source.size = strlen(GUOQINLUN_TEXT);
  } else if (target.current) {
    target.source = s_source;
  } else {
    if (!listedBook(path)) return fail("书库已变更，请重新选择");
    SdSession sd;
    if (!sd.ok) return fail("无法读取 TF 卡");
    File f = SD_MMC.open(path);
    if (!f || f.isDirectory()) return fail("找不到这个文件");
    target.source = bookio::stampOf(f);
  }
  target.path = path;
  return true;
}

static bool validSelection(const BookSelection &target) {
  if (!target.path.length()) return false;
  if (target.current) return s_open && s_path == target.path && (s_builtin || target.source == s_source);
  return (!s_open || s_path != target.path) && (target.path == BUILTIN_PATH || listedBook(target.path));
}

// 在读书和书库详情共用同一条分段分页路径。调用方持有 SdSession。
static bool paginateFile(const String &base, const BookMeta &meta, const Layout &layout, std::vector<uint32_t> &pages) {
  File f = SD_MMC.open(base + ".txt");
  if (!f || f.size() != meta.len) return false;
  bookio::FileText rd(f);
  ProgressCtx pc{"正在排版", millis(), -1};
  return paginate(meta, layout, nullptr, &rd, 256 * 1024, pages, onProgress, &pc);
}

bool bookDescribe(const BookSelection &target, const Layout &layout, BookDetails &info) {
  if (!validSelection(target)) return fail("书库已变更，请重新选择");
  info = BookDetails();
  if (target.current) {
    info.title = bookTitle();
    info.author = bookAuthor();
    info.characters = bookCharacterCount();
    info.chapters = s_m.ch.size();
    info.pages = bookPageCount();
    info.page = bookPage() + 1;
    info.permille = bookPermille();
    return true;
  }
  const String &path = target.path;
  const bool builtin = path == BUILTIN_PATH;
  const String base = builtin ? String() : bookcache::baseFor(path);
  bookio::CpuBoost boost;
  SdSession sd(!builtin);
  if (!sd.ok) return fail("无法读取 TF 卡");
  PreparedBook book;
  auto &meta = book.meta;
  auto &pages = book.pages;
  if (builtin) {
    importMemory(GUOQINLUN_TEXT, strlen(GUOQINLUN_TEXT), meta, CHAPTER_MAX);
    meta.author = GUOQINLUN_AUTHOR;
    TextSpan span;
    span.p = GUOQINLUN_TEXT;
    span.len = span.total = meta.len;
    if (!paginate(meta, layout, &span, nullptr, 0, pages)) return fail("排版失败");
  } else {
    File f = SD_MMC.open(path);
    if (!f || f.isDirectory() || !(bookio::stampOf(f) == target.source)) return fail("文件已更改，请重新选择");
    if (!f.size()) return fail("是空文件");
    if (!book.load(f, path, base, target.source, layout)) return false;
    f.close();
    if (!book.cached || !bookcache::loadPages(base, meta.len, layout, pages)) {
      if (pages.empty() && !paginateFile(base, meta, layout, pages)) return fail("排版失败");
      bookcache::savePages(base, meta.len, layout, pages);
    }
    if (!book.cached) bookcache::trim(s_base);
  }
  info.title = meta.title.empty() ? titleFromPath(path) : String(meta.title.c_str());
  info.author = meta.author.c_str();
  info.characters = bookcache::characterCount(base, meta);
  info.chapters = meta.ch.size();
  info.pages = pages.size();
  info.page = std::upper_bound(pages.begin(), pages.end(), progressLoad(path)) - pages.begin();
  info.permille = progressPermille(path);
  return true;
}

bool bookDeleteCurrent(const String &confirmedPath) {
  if (!s_open || s_builtin || !s_base.length() || confirmedPath != s_path) {
    s_err = "当前书籍已变更或不可删除";
    return false;
  }
  BookSelection target;
  return bookSelect(confirmedPath, target) && bookDeleteSelected(target);
}

bool bookDeleteSelected(const BookSelection &target) {
  const String &path = target.path;
  if (path == BUILTIN_PATH || !validSelection(target)) {
    s_err = "书籍已变更或不可删除";
    return false;
  }
  SdSession sd;
  if (!sd.ok) { s_err = "无法读取 TF 卡"; return false; }
  // 传书可能已覆盖同名文件，不能按旧页面上的信息删除新书。
  File f = SD_MMC.open(path);
  if (!f || f.isDirectory() || !(bookio::stampOf(f) == target.source)) {
    s_err = "文件不存在或已更改，请重新打开";
    return false;
  }
  f.close();
  if (!SD_MMC.remove(path)) {
    s_err = "无法删除原文件，请检查 TF 卡";
    return false;
  }
  // 原文件已删除，不能再回到旧阅读页或让延迟保存重建进度。
  bool cacheOk = bookcache::removeBook(bookcache::baseFor(path));
  bool historyOk = libraryForget(path);
  if (target.current) closeBook();
  s_err = cacheOk && historyOk ? "" : "部分缓存或阅读记录未清除";
  return true;
}

const std::vector<Chapter> &bookChapters() { return s_m.ch; }

const char *bookSpan(uint32_t off, uint32_t len) {
  const TextSpan &s = curSpan();
  if (!s.p || !s.covers(off, off + len)) return nullptr;
  return s.p + (off - s.base);
}

const char *bookTextAt(uint32_t off, uint32_t len) {
  if (!s_open || off >= s_m.len || len == 0) return nullptr;
  if (len > s_m.len - off) len = s_m.len - off;
  const uint32_t end = off + len;
  if (!ensureWindow(off, end + std::min(256u, s_m.len - end))) return nullptr;
  return bookSpan(off, len);
}

int bookChapterAt(uint32_t off) {
  auto it = std::upper_bound(s_m.ch.begin(), s_m.ch.end(), off, [](uint32_t o, const Chapter &c) { return o < c.off; });
  return (int)(it - s_m.ch.begin()) - 1;
}

String bookChapterTitle(int i) {
  if (i < 0 || i >= (int)s_m.ch.size()) return "";
  String s;
  s.concat(s_m.titles.data() + s_m.ch[i].tOff, s_m.ch[i].tLen);
  return s;
}

// =====================================================================
// 分页
// =====================================================================
void bookPaginate(const Layout &L, uint32_t keepOffset) {
  if (!s_open) return;
  s_pages.clear();
  s_page = 0;
  s_readingPosition = std::min(keepOffset, s_m.len);
  uint32_t t0 = millis();
  // 查分页表、顺读正文、保存新表共用一次挂载，内置文章不通电。
  SdSession sd(!s_builtin);
  const bool fromCache = !s_builtin && sd.ok && bookcache::loadPages(s_base, s_m.len, L, s_pages);
  if (!fromCache) {
    bookio::CpuBoost boost;
    bool ok;
    if (s_builtin || s_tw.whole()) {
      ProgressCtx pc{"正在排版", millis(), -1};
      ok = paginate(s_m, L, &curSpan(), nullptr, 0, s_pages, onProgress, &pc);
    } else {
      s_tw.release();
      ok = sd.ok && paginateFile(s_base, s_m, L, s_pages);
    }
    if (!ok || s_pages.empty()) {
      // 半张页表不能用于跳转或保存进度。保留字节位置，下次绘制时可以重试。
      s_pages.clear();
      fail("排版失败，请检查 TF 卡");
      return;
    } else if (!s_builtin && sd.ok) {
      bookcache::savePages(s_base, s_m.len, L, s_pages);
    }
  }
  rememberLayout(L);
  s_err = "";
  s_page = bookPageOf(s_readingPosition);
  Serial.printf("[书] 《%s》%d 页（%s），%lu ms，当前第 %d 页\n", s_title.c_str(), (int)s_pages.size(),
                fromCache ? "分页表缓存" : "重新排版", (unsigned long)(millis() - t0), s_page + 1);
}

bool bookPaginatedWith(const Layout &L) { return !s_pages.empty() && s_L == L; }
int bookPageCount() { return s_pages.size(); }
int bookPage() { return s_page; }

void bookSetPage(int p) {
  if (s_pages.empty()) return;
  int page = constrain(p, 0, (int)s_pages.size() - 1);
  if (page != s_page) s_readingPosition = s_pages[page];
  s_page = page;
}

int bookPageOf(uint32_t off) {
  auto it = std::upper_bound(s_pages.begin(), s_pages.end(), off);
  int p = (int)(it - s_pages.begin()) - 1;
  return p < 0 ? 0 : p;
}

uint32_t bookOffset() { return s_pages.empty() ? s_readingPosition : s_pages[s_page]; }
uint32_t bookReadingPosition() { return s_readingPosition; }

int bookPermille() {
  if (s_pages.size() <= 1 || s_page >= (int)s_pages.size() - 1) return s_pages.empty() ? 0 : 1000;
  return (int)((uint64_t)bookOffset() * 1000 / (s_m.len ? s_m.len : 1));
}

int bookPageLines(int p, TextLine *out, int maxLines) {
  if (p < 0 || p >= (int)s_pages.size()) return 0;
  // 这一页（到下一页起点）再往后 4KB 要在窗口里：排版要看到行尾后面那个字
  uint32_t start = s_pages[p], end = p + 1 < (int)s_pages.size() ? s_pages[p + 1] : s_m.len;
  if (!ensureWindow(start > 0 ? start - 1 : 0, end + std::min(4096u, s_m.len - end))) return -1;
  int cnt = 0;
  layoutPage(curSpan(), s_m, s_L, start, out, maxLines, &cnt);
  return cnt;
}
