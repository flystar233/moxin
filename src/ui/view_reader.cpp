// 阅读界面（竖拿）：页眉章节名，正文，页脚页码、时间、电量
#include "core/settings.h"
#include "reader/controller.h"
#include "reader_layout.h"
#include "text/utf8.h"
#include "views.h"
#include "voice/tts.h"

class ReaderView : public View {
 public:
  ReaderView() { reader::ensureOpen(); }
  const char *name() const override { return "reader"; }
  Root rootKind() const override { return Root::Reader; }
  uint32_t idleMs() const override { return IDLE_READ_MS; }
  int fullEvery() const override { return settings().fullEvery; }
  void onShow() override { reader::ensureLayout(); }
  void onTap(runtime::TapAction action) override {
    if (action == runtime::TapAction::TogglePause) tts::togglePause();
    else if (action == runtime::TapAction::TurnPage) reader::turn(+1);
  }
  void draw() override;
  void onKey(Key k, Press p) override;

 private:
  uint32_t lastShort_ = 0;
};

View *newReaderView() { return new ReaderView(); }

static void handleSpeechKey(Key k, Press p) {
  // 正在朗读：短按上一页/下一页 = 上一句/下一句，长按 = 上一章/下一章（接着念）；
  // 播放和暂停时都用短按切换，长按打开阅读菜单。
  if (k == Key::Menu) {
    if (p == Press::Short) tts::togglePause();
    else if (p == Press::Long) app::push(newReaderMenu());
    return;
  }
  if (p == Press::Repeat) return;  // 一直按着不要连续跳句，每次都要重新请求
  int dir = k == Key::Next ? 1 : -1;
  if (p == Press::Long) {
    const auto &ch = bookChapters();
    int ci = bookChapterAt(tts::offset());
    if (dir > 0) {
      if (ci + 1 < (int)ch.size()) tts::jumpTo(ch[ci + 1].off);
    } else if (ci >= 0) {
      tts::jumpTo(ch[ci].off);
    }
  } else {
    if (dir > 0) {
      if (!tts::nextSentence()) app::toast("已经是最后一句", "", 800);
    } else {
      if (!tts::prevSentence()) app::toast("已经是第一句", "", 800);
    }
  }
}

void ReaderView::onKey(Key k, Press p) {
  if (tts::active()) {
    handleSpeechKey(k, p);
    return;
  }
  if (k == Key::Menu) {
    if (p == Press::Short) app::push(newReaderMenu());
    else if (p == Press::Long) app::push(bookChapters().empty() ? newJumpView() : newTocView());
    return;
  }
  int dir = k == Key::Next ? 1 : -1;
  if (p == Press::Short) {
    uint32_t now = millis();
    if (now - lastShort_ < KEY_MIN_GAP_MS) return;  // 开关抖动造成的连按丢掉（文档）
    lastShort_ = now;
    reader::turn(dir);
    return;
  }
  // 长按：有章节就跳章（下一章 / 本章开头），没有章节就连续翻页
  if (!bookChapters().empty()) {
    if (dir > 0) reader::nextChapter();
    else reader::prevChapter();
  } else {
    reader::turn(dir);
  }
}

static void drawHeader(const ui::ReaderGeometry &g, int ci) {
  const int W = g.W;
  String head = ci >= 0 ? bookChapterTitle(ci) : bookTitle();
  int hb = g.headH - gfx::px(7);
  gfx::text(g.mx, hb, gfx::fit(head, Font::Small, W - 2 * g.mx), Font::Small);
  gfx::dottedHLine(g.mx, g.headH - 2, W - 2 * g.mx, max(2, gfx::px(2)));
}

static bool drawBody(const ui::ReaderGeometry &g) {
  static TextLine lines[64];
  int n = bookPageLines(bookPage(), lines, g.lines);
  if (n < 0) {
    drawBusyBox("读取失败，请检查 TF 卡");
    return false;
  }
  const int asc = gfx::bodyAscent();
  const int maxW = g.W - 2 * g.mx;
  const int indent = 2 * gfx::bodySize();
  for (int k = 0; k < n; k++) {
    const TextLine &ln = lines[k];
    if (ln.kind == LINE_BLANK) continue;
    const char *t = bookSpan(ln.start, ln.len);  // 这一行的字（在窗口里）
    if (!t) continue;
    int y = g.top + asc + k * g.lh;
    int x = g.mx + (ln.kind == LINE_PARA ? indent : 0);
    int avail = maxW - (ln.kind == LINE_PARA ? indent : 0);
    bool bold = ln.kind == LINE_HEADING;
    if (bold) x = g.mx + max(0, (maxW - ln.width) / 2);
    // 两端对齐：把行尾剩下的空白分到字间。英文单词里面的字母之间不拉开
    auto stretch = [](uint32_t a, uint32_t b) { return !(a < 0x80 && isalnum(a) && b < 0x80 && isalnum(b)); };
    int gaps = 0;
    if (ln.justify) {
      uint32_t prev = 0;
      for (uint32_t i = 0; i < ln.len;) {
        uint32_t cp = utf8Next(t, ln.len, i);
        if (prev && stretch(prev, cp)) gaps++;
        prev = cp;
      }
    }
    int extra = ln.justify ? avail - ln.width : 0;
    if (extra < 0 || extra > gfx::bodySize() * 3) extra = 0;  // 差太多（英文长词）就不拉了
    int done = 0, acc = 0;
    uint32_t prev = 0;
    for (uint32_t i = 0; i < ln.len;) {
      uint32_t cp = utf8Next(t, ln.len, i);
      if (prev && stretch(prev, cp)) done++;
      int off = gaps > 0 ? extra * done / gaps : 0;
      gfx::bodyGlyph(x + acc + off, y, cp, bold);
      acc += gfx::bodyAdvance(cp);
      prev = cp;
    }
  }
  return true;
}

static void drawFooter(const ui::ReaderGeometry &g, int ci) {
  const int W = g.W, H = g.H;
  const SysState &s = app::sys();
  char buf[48];
  const int footH = gfx::lineH(Font::Small) + gfx::px(8);
  const int fy = H - footH - gfx::px(2);
  const int trackW = W - 2 * g.mx;
  const int pm = bookPermille();
  gfx::dottedHLine(g.mx, fy, trackW, max(2, gfx::px(2)));
  if (pm > 0) {
    int pw = max(2, trackW * pm / 1000);
    gfx::d().fillRect(g.mx, fy, pw, max(2, gfx::px(1)), EPD_BLACK);
    if (pm < 1000) gfx::d().fillCircle(g.mx + pw, fy + max(1, gfx::px(1)) / 2, max(2, gfx::px(1)), EPD_BLACK);
  }
  int fb = H - gfx::px(7);
  if (ci >= 0) {
    const auto &ch = bookChapters();
    int p0 = bookPageOf(ch[ci].off);
    int p1 = ci + 1 < (int)ch.size() ? bookPageOf(ch[ci + 1].off) : bookPageCount();
    snprintf(buf, sizeof(buf), "本章 %d / %d", bookPage() - p0 + 1, max(1, p1 - p0));
  } else {
    snprintf(buf, sizeof(buf), "%d / %d", bookPage() + 1, bookPageCount());
  }
  gfx::text(g.mx, fb, buf, Font::Small);
  if (app::sleepBadge()) {
    String s = "休眠中 · 按键继续";
    int sw = gfx::textW(s, Font::Small) + gfx::px(8);
    gfx::badge(W / 2 - sw / 2, fb, s, Font::Small, true);
  } else if (tts::active()) {
    snprintf(buf, sizeof(buf), "%d.%d%% · %s", pm / 10, pm % 10, tts::statusText().c_str());
    gfx::textCenter(W / 2, fb, buf, Font::Small);
  } else {
    snprintf(buf, sizeof(buf), "%d.%d%%", pm / 10, pm % 10);
    gfx::textCenter(W / 2, fb, buf, Font::Small);
  }
  const int bw = gfx::px(20), bh = gfx::px(10);
  int by = fb - gfx::ascent(Font::Small) / 2 - bh / 2;
  const int batLeft = gfx::battery(W - g.mx - bw - 2, by, bw, bh, s.bat.ok ? s.bat.soc : 0, s.usb);
  if (s.timeOk) snprintf(buf, sizeof(buf), "%02d:%02d", s.now.hour, s.now.minute);
  else strcpy(buf, "--:--");
  gfx::textRight(batLeft + 2 - gfx::px(8), fb, buf, Font::Small);
}

void ReaderView::draw() {
  if (!reader::ensureLayout(false)) {
    drawBusyBox("排版失败，请检查 TF 卡");
    return;
  }
  const auto g = ui::readerGeometry();
  int ci = bookChapterAt(bookOffset());
  drawHeader(g, ci);
  if (drawBody(g)) drawFooter(g, ci);
}
