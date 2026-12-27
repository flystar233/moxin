// 桌面界面（横放在支架上）。版式见 docs/mockups-426/桌面A_细化.png：
//   顶行：日期 星期 …… 农历 · 节气  电量
//   中间：左边大时钟；右边细竖线隔出读数栏（二氧化碳、温度、湿度，超标时标签旁反白"该开窗了"）
//         没有 CO2 传感器（温湿度也读不到）就不要右栏，时钟在整行居中
//   底部：细线；在读《书名》章节 …… 百分比；最下面一条细线当进度条，读过的部分加粗
#include "core/lunar.h"
#include "core/settings.h"
#include "gfx.h"
#include "reader/library.h"
#include "views.h"

static const char *WEEK[] = {"日", "一", "二", "三", "四", "五", "六"};

class DeskView : public View {
 public:
  const char *name() const override { return "desk"; }
  Root rootKind() const override { return Root::Desk; }
  uint32_t idleMs() const override { return IDLE_DESK_MS; }
  int fullEvery() const override { return DESK_FULL_EVERY; }
  void onShow() override { minute_ = app::sys().timeOk ? app::sys().now.minute : -1; }
  void onTick() override {
    int m = app::sys().timeOk ? app::sys().now.minute : -1;
    if (m != minute_) {  // 每分钟局刷一次
      minute_ = m;
      app::invalidate(Refresh::Partial);
    }
  }
  void onKey(Key k, Press p) override {
    if (k == Key::Menu && p == Press::Short) app::push(newDeskMenu());
    else if (k == Key::Menu && p == Press::Long) app::enterReading();  // 长按菜单：切到阅读（文档）
    else if (p == Press::Short) { app::refreshSensors(true); app::invalidate(Refresh::Partial); }
  }
  void draw() override;

 private:
  int minute_ = -1;
};

View *newDeskView() { return new DeskView(); }

static int P(int v) { return gfx::px(v); }  // 按 400×300 定的尺寸，800×480 上 ×1.6

// 桌面右栏环境传感器的极简微图标（10×10 逻辑像素基准）
static void sensorIcon(int cx, int cy, int kind) {
  auto &d = gfx::d();
  if (kind == 0) {
    // 三道气流。两种屏幕分别按原生像素绘制，保留弧线之间的白缝。
    static const uint8_t wind16[] PROGMEM = {
      0x03, 0x80, 0x07, 0xc0, 0x04, 0xc0, 0x00, 0xce,
      0x3f, 0x9f, 0x3f, 0x13, 0x00, 0x03, 0xff, 0xfe,
      0xff, 0xfc, 0x00, 0x00, 0x1f, 0xc0, 0x1f, 0xe0,
      0x00, 0x60, 0x02, 0x60, 0x03, 0xe0, 0x01, 0xc0,
    };
    static const uint8_t wind10[] PROGMEM = {
      0x18, 0x00, 0x24, 0x00, 0x05, 0x80, 0x7a, 0x40,
      0x00, 0x40, 0xff, 0x80, 0x00, 0x00, 0x3c, 0x00,
      0x0a, 0x00, 0x04, 0x00,
    };
    if (P(10) >= 16) d.drawBitmap(cx - 8, cy - 8, wind16, 16, 16, EPD_BLACK);
    else d.drawBitmap(cx - 5, cy - 5, wind10, 10, 10, EPD_BLACK);
  } else if (kind == 1) {
    // 温度计
    int br = max(2, P(2));
    d.drawRoundRect(cx - max(1, P(1)), cy - P(5), max(3, P(3)), P(8), 1, EPD_BLACK);
    d.fillCircle(cx, cy + P(3), br, EPD_BLACK);
    d.drawFastVLine(cx, cy - P(2), P(5), EPD_BLACK);
  } else {
    // 湿度水滴
    d.fillCircle(cx, cy + P(2), max(2, P(3)), EPD_BLACK);
    d.fillTriangle(cx, cy - P(5), cx - max(2, P(3)), cy + P(1), cx + max(2, P(3)), cy + P(1), EPD_BLACK);
    d.drawPixel(cx - 1, cy + P(2), EPD_WHITE);
  }
}

void DeskView::draw() {
  const SysState &s = app::sys();
  const int W = gfx::W(), H = gfx::H(), M = P(24);
  char buf[64];

  // ---- 顶行状态栏 ----
  const int hb = P(29);
  const int bw = P(18), bh = P(9);
  int numTop = gfx::glyphTop(Font::NumSmall, '0');
  int xr = gfx::battery(W - M - bw - P(2), hb - numTop / 2 - bh / 2, bw, bh,
                        s.bat.ok ? s.bat.soc : 0, s.usb);
  xr -= P(5);
  if (s.bat.ok) {
    snprintf(buf, sizeof(buf), "%d%%", s.bat.soc);
    xr -= gfx::textW(buf, Font::NumSmall);
    gfx::text(xr, hb, buf, Font::NumSmall);
  }
  if (s.bat.ok && !s.usb && s.bat.mv && s.bat.mv < BAT_LOW_MV) {
    int lw = gfx::textW("电量低", Font::Small) + P(8);
    xr -= P(8) + lw;
    gfx::badge(xr, hb, "电量低", Font::Small, true);
  }
  if (s.timeOk) {
    snprintf(buf, sizeof(buf), "%d月%d日", s.now.month, s.now.day);
    int dx = gfx::textBold(M, hb, buf, Font::Ui);
    snprintf(buf, sizeof(buf), " · 星期%s", WEEK[s.now.weekday % 7]);
    gfx::text(M + dx, hb, buf, Font::Ui);
    LunarDate l;
    String right;
    if (lunarFromSolar(s.now.year, s.now.month, s.now.day, l)) right = lunarText(l).c_str();
    int since;
    int t = solarTermLatest(s.now.year, s.now.month, s.now.day, since);
    if (t >= 0) right += String(right.length() ? " · " : "") + solarTermName(t);
    if (right.length()) gfx::textRight(xr - P(14), hb, right, Font::Small);
  }
  gfx::hline(M, P(42), W - 2 * M);

  // ---- 中间：大时钟 + 右侧环境卡片 ----
  const int top = P(49), bot = H - P(72);
  const bool col = s.co2Present;
  const int colX = col ? W * 33 / 50 : W - M;
  const int leftR = col ? colX - P(10) : W - M;

  if (s.timeOk) {
    snprintf(buf, sizeof(buf), "%02d:%02d", s.now.hour, s.now.minute);
    int gTop = 0, gBot = 0;
    gfx::glyphBounds(Font::Clock, '0', gTop, gBot);
    int midY = (top + bot) / 2 - (s.clockStep > 1 ? P(7) : 0);
    int base = midY + (gTop - gBot) / 2;
    if (col) {
      int cw = gfx::textW(buf, Font::Clock);
      int cx = max(M, M + (leftR - M - cw) / 2);
      gfx::text(cx, base, buf, Font::Clock);
    } else {
      gfx::textCenter(W / 2, base, buf, Font::Clock);
    }
  } else {
    const int mid = (top + bot) / 2;
    const int center = col ? (M + leftR) / 2 : W / 2;
    gfx::textCenter(center, mid - P(24), "--:--", Font::Value);
    gfx::textCenterBold(center, mid + P(4), "还没对时", Font::Ui);
    gfx::textCenter(center, mid + P(26), "系统设置 → 日期与时间 → 现在联网对时", Font::Small);
  }

  if (s.clockStep > 1) {
    String note = String("深睡中 · 每 ") + int(s.clockStep) + " 分钟更新";
    int nw = gfx::textW(note, Font::Small) + P(8);
    int cx = col ? (M + leftR) / 2 : W / 2;
    gfx::badge(cx - nw / 2, bot - P(5), note, Font::Small, false);
  }

  if (col) {
    gfx::d().drawFastVLine(colX, top + P(6), bot - top - P(12), EPD_BLACK);
    gfx::d().drawFastHLine(colX - P(2), top + P(6), P(5), EPD_BLACK);
    gfx::d().drawFastHLine(colX - P(2), bot - P(6), P(5), EPD_BLACK);
    struct Row { const char *label, *unit; String value; bool alarm; };
    Row rows[3] = {
        {"二氧化碳", "ppm", s.clim.ok ? String(s.clim.co2) : String("--"), s.clim.ok && s.clim.co2 >= 1000},
        {"温度", "\xC2\xB0" "C", s.clim.ok ? String(s.clim.temp, 1) : String("--"), false},
        {"湿度", "%", s.clim.ok ? String((int)(s.clim.rh + 0.5f)) : String("--"), false},
    };
    const int x0 = colX + P(14), rw = W - M - x0, pitch = (bot - top) / 3;
    for (int i = 0; i < 3; i++) {
      const int yTop = top + pitch * i;
      if (i > 0) gfx::dottedHLine(x0, yTop, rw, max(2, P(3)));
      const int lb = yTop + P(17);
      sensorIcon(x0 + P(5), lb - P(4), i);
      gfx::text(x0 + P(13), lb, rows[i].label, Font::Small);
      if (rows[i].alarm) {
        int tw = gfx::textW("该开窗了", Font::Small) + P(8);
        gfx::badge(W - M - tw, lb, "该开窗了", Font::Small, true);
      }
      const int vb = yTop + pitch - P(10);
      int vw = gfx::text(x0, vb, rows[i].value, Font::Value);
      gfx::text(x0 + vw + P(5), vb, rows[i].unit, Font::Small);
    }
  }

  // ---- 底部：在读卡片与胶囊进度条 ----
  const int ry = H - P(72);
  gfx::hline(M, ry, W - 2 * M);
  const String last = libraryLastPath();
  const int pm = progressPermille(last);
  const int b2 = ry + P(29);
  String pct = pm >= 0 ? String(pm / 10) + "%" : String("");
  int pw = pct.length() ? gfx::textW(pct, Font::Num) : 0;
  if (pw) gfx::textRight(W - M, b2, pct, Font::Num);
  int x = M;
  x += gfx::badge(x, b2, "在读", Font::Small, true) + P(8);
  const int room = W - M - (pw ? pw + P(16) : 0);
  String title = "《" + titleFromPath(last) + "》";
  x += gfx::textBold(x, b2, gfx::fit(title, Font::Ui, max(P(30), room - x)), Font::Ui) + P(6);
  String ch = libraryLastChapter();
  if (ch.length() && room - x > P(30)) gfx::text(x, b2, gfx::fit(ch, Font::Small, room - x), Font::Small);

  const int py = ry + P(46), ph = max(4, P(4)), rad = ph / 2, barW = W - 2 * M;
  gfx::fillRoundStipple(M, py, barW, ph, rad, 0);
  gfx::d().drawRoundRect(M, py, barW, ph, rad, EPD_BLACK);
  if (pm > 0) {
    int fw = max(ph, barW * pm / 1000);
    gfx::d().fillRoundRect(M, py, fw, ph, rad, EPD_BLACK);
    if (pm < 1000) gfx::d().fillCircle(M + fw, py + ph / 2, max(2, P(3)), EPD_BLACK);
  }
}
