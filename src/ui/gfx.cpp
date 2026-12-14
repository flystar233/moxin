#include "gfx.h"

#include <U8g2_for_Adafruit_GFX.h>

#include "config.h"
#include "app/app.h"
#include "reader/guoqinlun.h"  // EXTRA_GLYPHS：文泉驿里没有的几个字
#include "text/font.h"
#include "ui_fonts_generated.h"
#include "text/utf8.h"

namespace gfx {

static U8G2_FOR_ADAFRUIT_GFX u8g2;
static EFont s_body;
static uint8_t *s_wqyW = nullptr;  // 文泉驿 16 每个字的宽度，0xFF = 还没量
// 界面固定文字由 tools/ui_fonts.py 从完整字库生成。
// 小屏还是用 U8g2 的文泉驿 16 / 12
static EFont s_ui, s_small, s_clock, s_num54, s_num34, s_num24;
static bool s_bigUi = false;

}  // namespace gfx
#define EMBED(n)                                                         extern const uint8_t n##_start[] asm("_binary_data_" #n "_efnt_start");   extern const uint8_t n##_end[] asm("_binary_data_" #n "_efnt_end");
EMBED(desk_clock)
EMBED(desk_num54)
EMBED(desk_num34)
EMBED(desk_num24)
// U8g2_for_Adafruit_GFX.cpp 里的函数（头文件没声明）：字体里没有这个字返回 nullptr
const uint8_t *u8g2_font_get_glyph_data(u8g2_font_t *u8g2, uint16_t encoding);
namespace gfx {

static bool bigScreen() { return max(d().width(), d().height()) >= 600; }

static const EFont *efontFor(Font f) {
  if (!s_bigUi) return nullptr;
  if (f == Font::Ui) return &s_ui;
  if (f == Font::Small) return &s_small;
  const EFont *e = f == Font::Clock ? &s_clock : f == Font::Value ? &s_num54 : f == Font::Num ? &s_num34
                 : f == Font::NumSmall ? &s_num24 : nullptr;
  return e && e->loaded() ? e : nullptr;
}

static const uint8_t *u8font(Font f) {
  bool big = bigScreen();
  switch (f) {
    case Font::Small: return u8g2_font_wqy12_t_gb2312;
    case Font::Value: return big ? u8g2_font_logisoso46_tf : u8g2_font_logisoso28_tf;
    case Font::Clock: return big ? u8g2_font_logisoso92_tn : u8g2_font_logisoso62_tn;
    case Font::Num: return u8g2_font_logisoso28_tf;
    case Font::NumSmall: return u8g2_font_wqy12_t_gb2312;
    default: return u8g2_font_wqy16_t_gb2312;
  }
}

// U8g2_for_Adafruit_GFX 每次 setFont 都会把透明模式关掉、背景色默认 0（= EPD_WHITE），
// 所以每次都要重新 setFontMode(1)，否则反白的字会连字框一起涂成白块
static void use(Font f, uint16_t fg) {
  u8g2.setFont(u8font(f));
  u8g2.setFontMode(1);
  u8g2.setForegroundColor(fg);
  u8g2.setBackgroundColor(fg == EPD_BLACK ? EPD_WHITE : EPD_BLACK);
}

void begin() {
  d().begin();
  u8g2.begin(d());
  u8g2.setFontDirection(0);
  use(Font::Ui, EPD_BLACK);
  if (bigScreen()) {
    s_bigUi = s_ui.loadMem(uiFont26, sizeof(uiFont26)) && s_small.loadMem(uiFont20, sizeof(uiFont20));
    if (!s_bigUi) Serial.println("[界面] 固件里的界面字体坏了，用文泉驿");
    s_clock.loadMem(desk_clock_start, desk_clock_end - desk_clock_start);
    s_num54.loadMem(desk_num54_start, desk_num54_end - desk_num54_start);
    s_num34.loadMem(desk_num34_start, desk_num34_end - desk_num34_start);
    s_num24.loadMem(desk_num24_start, desk_num24_end - desk_num24_start);
  }
}

EpdPanel &d() { return panel(); }
int W() { return d().width(); }
int H() { return d().height(); }
int px(int v) { return (v * min(d().width(), d().height()) + 150) / 300; }
void setRotation(uint8_t rot) { d().setRotation(rot & 3); }
void clear() { d().fillScreen(EPD_WHITE); }

// 界面字体里没有全角空格（U+3000），换成两个半角空格
static const char *norm(const char *s, String &tmp) {
  if (!strstr(s, "\xE3\x80\x80")) return s;
  tmp = s;
  tmp.replace("\xE3\x80\x80", "  ");
  return tmp.c_str();
}

static void drawBits(const Glyph &g, int x, int y, uint16_t color) {
  const int stride = (g.w + 7) / 8;
  for (int r = 0; r < g.h; r++)
    for (int c = 0; c < g.w; c++)
      if (g.bits[r * stride + (c >> 3)] & (0x80 >> (c & 7))) d().drawPixel(x + g.xo + c, y - g.yo + r, color);
}

// 动态书名、章节等按当前界面字号绘制。测宽和渲染必须使用相同的缩放及前进宽度。
static int scaledGlyph(const Glyph &g, int size, int target, int x, int y, uint16_t color, bool draw) {
  auto scale = [=](int v) { return (v * target + (v < 0 ? -size / 2 : size / 2)) / size; };
  if (draw && g.w && g.h) {
    const int w = max(1, scale(g.w)), h = max(1, scale(g.h)), stride = (g.w + 7) / 8;
    x += scale(g.xo);
    y -= scale(g.yo);
    for (int row = 0; row < h; ++row) {
      const uint8_t *src = g.bits + ((2 * row + 1) * g.h / (2 * h)) * stride;
      for (int col = 0; col < w; ++col) {
        int u = (2 * col + 1) * g.w / (2 * w);
        if (src[u / 8] & (0x80 >> (u & 7))) d().drawPixel(x + col, y + row, color);
      }
    }
  }
  return max(1, scale(g.adv));
}

static int runE(const EFont &F, int x, int y, const char *s, uint16_t color, bool draw) {
  const bool ui = &F == &s_small || &F == &s_ui;
  // 阅读时复用内存中的正文字库。桌面重建睡前帧时使用一致的板载字形。
  const bool useBody = ui && s_body.loaded() && s_body.size() && app::rootIsReader();
  uint32_t n = strlen(s), i = 0;
  int x0 = x;
  while (i < n) {
    uint32_t cp = utf8Next(s, n, i);
    Glyph g;
    int sourceSize;
    if (F.glyph(cp, g)) {
      if (draw) drawBits(g, x, y, color);
      x += g.adv;
    } else if (useBody && s_body.glyph(cp, g)) {
      x += scaledGlyph(g, s_body.size(), F.size(), x, y, color, draw);
    } else if (ui && (sourceSize = boardGlyph(cp, g))) {
      x += scaledGlyph(g, sourceSize, F.size(), x, y, color, draw);
    } else if (!useBody && s_body.loaded() && s_body.glyph(cp, g) && s_body.size()) {
      x += scaledGlyph(g, s_body.size(), ui ? F.size() : s_body.size(), x, y, color, draw);
    } else {
      // 空板没有安装板载文楷，仍可显示文泉驿收录的常用汉字。
      if (ui && cp < 0x10000) {
        use(Font::Ui, color);
        if (u8g2_font_get_glyph_data(&u8g2.u8g2, cp)) {
          char b[5] = {};
          utf8Encode(cp, b);
          int w = u8g2.getUTF8Width(b);
          if (draw) u8g2.drawUTF8(x + (F.size() - w) / 2, y - (F.size() - 16) / 2, b);
          x += F.size();
          continue;
        }
      }
      int b = F.ascent();
      if (draw) d().drawRect(x + 1, y - b + 1, b - 2, b - 1, color);
      x += b;
    }
  }
  return x - x0;
}

// 界面字体（文泉驿，只有 GB2312 简体）里没有的字——繁体、生僻字、〇——用正文字库的字形补上；
// 正文字库也没有就画个小方框。当前字体要先 setFont
static bool uiHas(uint32_t cp) { return cp < 0x10000 && u8g2_font_get_glyph_data(&u8g2.u8g2, cp) != nullptr; }

static int boxW() { return u8g2.getFontAscent(); }

// 用 U8g2 画（draw = true）或只量宽度
static int run(int x, int y, const char *s, uint16_t color, bool draw) {
  uint32_t n = strlen(s), i = 0;
  // 先看有没有缺字，没有就整串交给 U8g2（快）
  bool missing = false;
  while (i < n) {
    uint32_t cp = utf8Next(s, n, i);
    if (cp >= 0x80 && !uiHas(cp)) { missing = true; break; }
  }
  if (!missing) return draw ? u8g2.drawUTF8(x, y, s) : u8g2.getUTF8Width(s);
  int x0 = x;
  String seg;
  auto flush = [&]() {
    if (!seg.length()) return;
    x += draw ? u8g2.drawUTF8(x, y, seg.c_str()) : u8g2.getUTF8Width(seg.c_str());
    seg = "";
  };
  i = 0;
  while (i < n) {
    uint32_t st = i;
    uint32_t cp = utf8Next(s, n, i);
    if (cp < 0x80 || uiHas(cp)) { seg.concat(s + st, i - st); continue; }
    flush();
    Glyph g;
    if (s_body.loaded() && s_body.glyph(cp, g)) {
      if (draw) drawBits(g, x, y, color);
      x += g.adv;
    } else {
      int b = boxW();
      if (draw) d().drawRect(x + 1, y - b + 1, b - 2, b - 1, color);
      x += b;
    }
  }
  flush();
  return x - x0;
}

int text(int x, int y, const char *s, Font f, uint16_t color) {
  String tmp;
  if (const EFont *F = efontFor(f)) return runE(*F, x, y, norm(s, tmp), color, true);
  use(f, color);
  return run(x, y, norm(s, tmp), color, true);
}

int textW(const char *s, Font f) {
  String tmp;
  if (const EFont *F = efontFor(f)) return runE(*F, 0, 0, norm(s, tmp), EPD_BLACK, false);
  u8g2.setFont(u8font(f));
  return run(0, 0, norm(s, tmp), EPD_BLACK, false);
}

void textCenter(int cx, int y, const String &s, Font f, uint16_t color) { text(cx - textW(s, f) / 2, y, s, f, color); }
void textRight(int xr, int y, const String &s, Font f, uint16_t color) { text(xr - textW(s, f), y, s, f, color); }

int ascent(Font f) {
  if (const EFont *F = efontFor(f)) return F->ascent();
  u8g2.setFont(u8font(f));
  return u8g2.getFontAscent();
}

int glyphTop(Font f, uint32_t cp) {
  Glyph g;
  if (const EFont *F = efontFor(f))
    if (F->glyph(cp, g)) return g.yo;
  return ascent(f);
}

void glyphBounds(Font f, uint32_t cp, int &top, int &bot) {
  Glyph g;
  if (const EFont *F = efontFor(f)) {
    if (F->glyph(cp, g)) {
      top = g.yo;
      bot = max(0, (int)g.h - (int)g.yo);
      return;
    }
  }
  top = ascent(f);
  bot = 0;
}

int lineH(Font f) {
  if (const EFont *F = efontFor(f)) return F->ascent() + F->descent();
  u8g2.setFont(u8font(f));
  return u8g2.getFontAscent() - u8g2.getFontDescent();
}

int textBold(int x, int y, const String &s, Font f, uint16_t color) {
  int w = text(x, y, s, f, color);
  text(x + 1, y, s, f, color);
  return w + 1;
}

void textCenterBold(int cx, int y, const String &s, Font f, uint16_t color) {
  int x = cx - (textW(s, f) + 1) / 2;
  textBold(x, y, s, f, color);
}

String fit(const String &s, Font f, int maxW) {
  if (textW(s, f) <= maxW) return s;
  const int ell = textW("…", f);
  String out;
  uint32_t i = 0, n = s.length();
  while (i < n) {
    uint32_t j = i;
    utf8Next(s.c_str(), n, j);
    String t = s.substring(0, j);
    if (textW(t, f) + ell > maxW) break;
    out = t;
    i = j;
  }
  return out + "…";
}

void battery(int x, int y, int w, int h, int pct, bool charging) {
  EpdPanel &g = d();
  int r = max(2, h / 5);
  g.drawRoundRect(x, y, w, h, r, EPD_BLACK);
  int nubH = max(4, h / 2);
  int nubW = max(2, px(1));
  g.fillRoundRect(x + w, y + (h - nubH) / 2, nubW, nubH, 1, EPD_BLACK);
  int innerW = w - 4;
  int fill = innerW * constrain(pct, 0, 100) / 100;
  if (pct > 0 && fill < 2) fill = 2;
  if (fill > 0) g.fillRoundRect(x + 2, y + 2, fill, h - 4, max(1, r - 1), EPD_BLACK);
  if (charging) {  // 闪电：在电池中间画一个带白边的高对比折线
    int cx = x + w / 2, cy = y + h / 2;
    int dx1 = max(2, w / 10), dy1 = max(3, h / 2 - 2);
    for (int ox = -1; ox <= 1; ox++) {
      g.drawLine(cx + 1 + ox, y + 1, cx - dx1 + ox, cy, EPD_WHITE);
      g.drawLine(cx - dx1 + ox, cy, cx + dx1 + ox, cy, EPD_WHITE);
      g.drawLine(cx + dx1 + ox, cy, cx - 1 + ox, y + h - 2, EPD_WHITE);
    }
    g.drawLine(cx + 1, y + 1, cx - dx1, cy, EPD_BLACK);
    g.drawLine(cx - dx1, cy, cx + dx1, cy, EPD_BLACK);
    g.drawLine(cx + dx1, cy, cx - 1, y + h - 2, EPD_BLACK);
    (void)dy1;
  }
}

void hline(int x, int y, int w) { d().drawFastHLine(x, y, w, EPD_BLACK); }

void dottedHLine(int x, int y, int w, int step, uint16_t color) {
  EpdPanel &g = d();
  step = max(2, step);
  for (int i = 0; i < w; i += step) g.drawPixel(x + i, y, color);
}

void dottedVLine(int x, int y, int h, int step, uint16_t color) {
  EpdPanel &g = d();
  step = max(2, step);
  for (int i = 0; i < h; i += step) g.drawPixel(x, y + i, color);
}

static inline bool stippleHit(int x, int y, uint8_t density) {
  if (density == 0) return ((x & 1) == 0) && ((y & 1) == 0);
  if (density == 1) return ((x + y) & 1) == 0;
  return ((x & 1) == 0) || ((y & 1) == 0);
}

void fillStipple(int x, int y, int w, int h, uint8_t density, uint16_t color) {
  EpdPanel &g = d();
  for (int yy = y; yy < y + h; yy++)
    for (int xx = x; xx < x + w; xx++)
      if (stippleHit(xx, yy, density)) g.drawPixel(xx, yy, color);
}

void fillRoundStipple(int x, int y, int w, int h, int r, uint8_t density, uint16_t color) {
  if (r <= 1) { fillStipple(x, y, w, h, density, color); return; }
  EpdPanel &g = d();
  int r2 = r * r;
  for (int dy = 0; dy < h; dy++) {
    for (int dx = 0; dx < w; dx++) {
      int cx = dx < r ? r - dx : (dx >= w - r ? dx - (w - 1 - r) : 0);
      int cy = dy < r ? r - dy : (dy >= h - r ? dy - (h - 1 - r) : 0);
      if (cx > 0 && cy > 0 && cx * cx + cy * cy > r2) continue;
      if (stippleHit(x + dx, y + dy, density)) g.drawPixel(x + dx, y + dy, color);
    }
  }
}

void drawRoundFrame(int x, int y, int w, int h, int r, int thickness, uint16_t color) {
  EpdPanel &g = d();
  for (int i = 0; i < thickness; i++) {
    int rr = max(0, r - i);
    g.drawRoundRect(x + i, y + i, w - 2 * i, h - 2 * i, rr, color);
  }
}

void shadowCard(int x, int y, int w, int h, int r, int shadow, int border) {
  EpdPanel &g = d();
  if (shadow > 0) fillRoundStipple(x + shadow, y + shadow, w, h, r, 1, EPD_BLACK);
  g.fillRoundRect(x, y, w, h, r, EPD_WHITE);
  if (border > 0) drawRoundFrame(x, y, w, h, r, border, EPD_BLACK);
}

int badge(int x, int base, const String &s, Font f, bool filled) {
  const int tw = textW(s, f), padX = px(4), padY = max(2, px(2));
  const int asc = ascent(f);
  const int w = tw + 2 * padX;
  const int h = asc + 2 * padY;
  const int y = base - asc - padY + 1;
  const int r = max(2, px(3));
  if (filled) d().fillRoundRect(x, y, w, h, r, EPD_BLACK);
  else {
    d().fillRoundRect(x, y, w, h, r, EPD_WHITE);
    d().drawRoundRect(x, y, w, h, r, EPD_BLACK);
  }
  text(x + padX, base, s, f, filled ? EPD_WHITE : EPD_BLACK);
  return w;
}

void toggleSwitch(int rightX, int cy, bool on) {
  const int w = px(26), h = px(13), r = h / 2;
  const int x = rightX - w, y = cy - h / 2;
  const int kr = max(2, h / 2 - max(2, px(2)));
  EpdPanel &g = d();
  if (on) {
    g.fillRoundRect(x, y, w, h, r, EPD_BLACK);
    g.fillCircle(x + w - h / 2, cy, kr, EPD_WHITE);
  } else {
    g.fillRoundRect(x, y, w, h, r, EPD_WHITE);
    drawRoundFrame(x, y, w, h, r, max(1, px(1)), EPD_BLACK);
    g.fillCircle(x + h / 2, cy, kr, EPD_BLACK);
  }
}

// ---------------------------------------------------------------------
// 正文
// ---------------------------------------------------------------------
static const ExtraGlyph *extraGlyph(uint32_t cp) {
  for (const ExtraGlyph &g : EXTRA_GLYPHS)
    if (g.cp == cp) return &g;
  return nullptr;
}

static int wqyWidth(uint32_t cp) {
  if (cp >= 0x2E80 && cp < 0xFFF0 && !(cp >= 0xFF61 && cp <= 0xFFDC)) return 16;  // 中日韩文字、全角标点
  if (cp == '\t') return 16;
  if (cp >= 0x10000) return 16;
  if (s_wqyW && s_wqyW[cp] != 0xFF) return s_wqyW[cp];
  int w;
  if (extraGlyph(cp)) w = 16;
  else {
    char b[5] = {0};
    utf8Encode(cp, b);
    u8g2.setFont(u8g2_font_wqy16_t_gb2312);
    w = u8g2.getUTF8Width(b);
    if (w <= 0) w = 8;
  }
  if (s_wqyW) s_wqyW[cp] = w;
  return w;
}

bool bodyLoad(const String &path) {
  // 桌面补字不占用正文工作区，首次进入阅读才申请。
  static bool prepared = false;
  if (!prepared) {
    prepared = true;
    s_wqyW = (uint8_t *)ps_malloc(65536);
    if (s_wqyW) memset(s_wqyW, 0xFF, 65536);
    uint8_t *arena = (uint8_t *)ps_malloc(BODY_FONT_ARENA);
    uint8_t *adv = (uint8_t *)ps_malloc(65536);
    if (arena && adv) s_body.useArena(arena, BODY_FONT_ARENA, adv);
    else { free(arena); free(adv); }
  }
  if (path.length() == 0) { s_body.unload(); return true; }
  return s_body.load(path);
}
bool bodyIsEfnt() { return s_body.loaded(); }
String bodyPath() { return s_body.path(); }
int bodySize() { return s_body.loaded() ? s_body.size() : 16; }
int bodyAscent() {
  if (s_body.loaded()) return s_body.ascent();
  u8g2.setFont(u8g2_font_wqy16_t_gb2312);
  return u8g2.getFontAscent();
}

const uint8_t *bodyAdvances() { return s_body.loaded() ? s_body.advanceTable() : nullptr; }
int bodyAdvance(uint32_t cp) {
  if (s_body.loaded()) {
    int a = s_body.advance(cp);
    if (a) return a;
    if (cp == '\t') return s_body.size();
    return cp < 0x2E80 ? (s_body.size() + 1) / 2 : s_body.size();  // 字库里没有的字退回文泉驿画，宽度按字号占位
  }
  return wqyWidth(cp);
}

void bodyGlyph(int x, int baseline, uint32_t cp, bool bold) {
  EpdPanel &g = d();
  Glyph fg;
  if (s_body.loaded() && s_body.glyph(cp, fg)) {
    const int stride = (fg.w + 7) / 8;
    for (int r = 0; r < fg.h; r++) {
      const uint8_t *row = fg.bits + r * stride;
      for (int c = 0; c < fg.w; c++)
        if (row[c >> 3] & (0x80 >> (c & 7))) {
          g.drawPixel(x + fg.xo + c, baseline - fg.yo + r, EPD_BLACK);
          if (bold) g.drawPixel(x + fg.xo + c + 1, baseline - fg.yo + r, EPD_BLACK);
        }
    }
    return;
  }
  if (cp < 32 || isSpaceCp(cp)) return;
  if (const ExtraGlyph *e = extraGlyph(cp)) {
    int top = baseline - bodyAscent();
    for (int r = 0; r < 16; r++)
      for (int c = 0; c < 16; c++)
        if (e->rows[r] & (0x8000 >> c)) g.drawPixel(x + c, top + r, EPD_BLACK);
    return;
  }
  if (cp <= 0xFFFF) {
    use(Font::Ui, EPD_BLACK);
    u8g2.drawGlyph(x, baseline, (uint16_t)cp);
    if (bold) u8g2.drawGlyph(x + 1, baseline, (uint16_t)cp);
  }
}

// ---------------------------------------------------------------------
bool show(bool full) {
  uint32_t t0 = millis();
  bool ok = full ? d().refreshFull() : d().refreshPartial();
  Serial.printf("[屏] %s %lu ms%s\n", full ? "全刷" : "局刷", (unsigned long)(millis() - t0), ok ? "" : "（BUSY 超时）");
  return ok;
}

bool showClean() {
  uint32_t t0 = millis();
  bool ok = d().refreshClean();
  Serial.printf("[屏] 全刷（清残影）%lu ms%s\n", (unsigned long)(millis() - t0), ok ? "" : "（BUSY 超时）");
  return ok;
}

void screenshot(Stream &out) {
  const int w = W(), h = H();
  out.printf("P4\n%d %d\n", w, h);
  uint8_t row[(800 + 7) / 8];
  for (int y = 0; y < h; y++) {
    memset(row, 0, sizeof(row));
    for (int x = 0; x < w; x++)
      if (d().pixelBlack(x, y)) row[x >> 3] |= 0x80 >> (x & 7);
    out.write(row, (w + 7) / 8);
  }
}

}  // namespace gfx
