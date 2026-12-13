// 其他界面：跳转进度、关于本机、姿态校准、提示框、确认框、关机画面
#include <esp_heap_caps.h>

#include "board/storage.h"
#include "core/settings.h"
#include "gfx.h"
#include "list_view.h"
#include "menu_logic.h"
#include "input/events.h"
#include "input/motion.h"
#include "reader/book.h"
#include "reader/library.h"
#include "text/font.h"
#include "art_shutdown.h"
#include "views.h"
#include "widgets.h"

static int P(int v) { return gfx::px(v); }  // 尺寸按屏幕缩放（按 400×300 的小屏定的）
#define M ui::margin()

static void frame(const String &title, const char *hint) { ui::frame(title, hint); }
static void box(const String &title, const String &body, const String &hint) { ui::box(title, body, hint); }

void drawBusyBox(const char *msg) { box(msg, "", ""); }

void bootBanner(const char *msg) {
  gfx::clear();
  ui::BoxRect r = ui::box(msg);
  int pad = max(2, P(4));
  int w = min(gfx::W() - r.x, r.w + pad);
  int h = min(gfx::H() - r.y, r.h + pad);
  gfx::d().forcePartialRect(r.x, r.y, w, h);
  gfx::show(false);
}

// =====================================================================
// 提示框：叠在当前界面上，过一会儿或按任意键消失
// =====================================================================
class MessageView : public View {
 public:
  MessageView(const String &a, const String &b, uint32_t ms) : a_(a), b_(b), ms_(ms) {}
  const char *name() const override { return "message"; }
  bool overlay() const override { return true; }
  bool acceptsPose() const override { return false; }
  void draw() override {
    app::drawBelow(this);
    box(a_, b_, "");
    drawn_ = true;
  }
  void onTick() override {  // 从刷到屏上以后开始计时（刷屏本身要一秒左右）
    if (drawn_ && !at_) at_ = millis();
    if (ms_ && at_ && millis() - at_ > ms_) app::pop(Refresh::Partial);
  }
  void onKey(Key, Press) override { app::pop(Refresh::Partial); }

 private:
  String a_, b_;
  uint32_t ms_, at_ = 0;
  bool drawn_ = false;
};
View *newMessageView(const String &a, const String &b, uint32_t ms) { return new MessageView(a, b, ms); }

class ConfirmView : public View {
 public:
  ConfirmView(const String &t, const String &l, std::function<void()> yes) : t_(t), l_(l), yes_(yes) {}
  const char *name() const override { return "confirm"; }
  bool overlay() const override { return true; }
  bool acceptsPose() const override { return false; }
  void draw() override {
    app::drawBelow(this);
    ui::box(t_, l_, "翻页选择  ·  菜单确认  ·  长按取消", selected_ ? 1 : 0);
  }
  void onKey(Key k, Press p) override {
    if (k != Key::Menu) {
      if (p == Press::Short) {
        selected_ = !selected_;
        app::invalidate(Refresh::Partial);
      }
      return;
    }
    if (p != Press::Short && p != Press::Long) return;
    auto yes = yes_;
    bool execute = menu::confirm(selected_, p == Press::Long);
    app::pop(Refresh::Partial);
    if (execute && yes) yes();
  }

 private:
  bool selected_ = false;
  String t_, l_;
  std::function<void()> yes_;
};
View *newConfirmView(const String &t, const String &l, std::function<void()> yes) { return new ConfirmView(t, l, yes); }

// =====================================================================
// 跳转进度
// =====================================================================
class JumpView : public View {
 public:
  JumpView() : pm_(bookPermille()) { pm_ = pm_ / 10 * 10; }
  const char *name() const override { return "jump"; }
  void draw() override {
    const int W = gfx::W();
    char curStr[24];
    snprintf(curStr, sizeof(curStr), "当前 %d%%", bookPermille() / 10);
    ui::frame("跳转进度", "翻页 ±1%  ·  长按 ±10%  ·  菜单确认  ·  长按返回", curStr);
    const int top = ui::bodyTop(), bot = ui::bodyBottom();
    const int cy = (top + bot) / 2;

    char buf[32];
    snprintf(buf, sizeof(buf), "%d%%", pm_ / 10);
    gfx::textCenter(W / 2, cy - P(22), buf, Font::Value);

    const int barW = W - 4 * M, x = 2 * M, barY = cy - P(4), barH = max(6, P(9)), rad = barH / 2;
    gfx::fillRoundStipple(x, barY, barW, barH, rad, 0);
    gfx::d().drawRoundRect(x, barY, barW, barH, rad, EPD_BLACK);
    if (pm_ > 0) {
      int fw = max(barH, barW * pm_ / 1000);
      gfx::d().fillRoundRect(x, barY, fw, barH, rad, EPD_BLACK);
    }
    int tx = x + barW * pm_ / 1000;
    gfx::d().fillCircle(tx, barY + barH / 2, max(4, P(5)), EPD_BLACK);
    gfx::d().fillCircle(tx, barY + barH / 2, max(2, P(2)), EPD_WHITE);

    // 刻度线（0 / 25 / 50 / 75 / 100%）
    for (int k = 0; k <= 4; k++) {
      int kx = x + (barW - 1) * k / 4;
      gfx::d().drawFastVLine(kx, barY + barH + P(2), k % 2 == 0 ? P(4) : P(2), EPD_BLACK);
    }
    // 当前阅读位置标记
    int cx = x + barW * bookPermille() / 1000;
    gfx::d().fillTriangle(cx - P(4), barY + barH + P(12), cx + P(4), barY + barH + P(12), cx, barY + barH + P(6), EPD_BLACK);

    uint32_t off = target();
    int page = bookPageOf(off);
    int ci = bookChapterAt(off);
    snprintf(buf, sizeof(buf), "第 %d / %d 页", page + 1, bookPageCount());
    const int cardW = min(barW, W - 2 * M), cardX = (W - cardW) / 2;
    const int cardY = cy + P(24);
    const int cardH = ci >= 0 ? gfx::lineH(Font::Ui) + gfx::lineH(Font::Small) + P(18) : gfx::lineH(Font::Ui) + P(14);
    gfx::shadowCard(cardX, cardY, cardW, cardH, max(3, P(5)), max(1, P(2)), max(1, P(1)));
    gfx::textCenterBold(W / 2, cardY + P(8) + gfx::ascent(Font::Ui), buf, Font::Ui);
    if (ci >= 0) {
      String ch = gfx::fit(bookChapterTitle(ci), Font::Small, cardW - P(20));
      gfx::textCenter(W / 2, cardY + P(12) + gfx::lineH(Font::Ui) + gfx::ascent(Font::Small), ch, Font::Small);
    }
  }
  void onKey(Key k, Press p) override {
    if (k == Key::Menu) {
      if (p == Press::Short) {
        reader::gotoOffset(target());
        app::popToRoot(Refresh::Full);
      } else if (p == Press::Long) {
        app::pop();
      }
      return;
    }
    int step = p == Press::Short ? 10 : 100;
    pm_ = constrain(pm_ + (k == Key::Next ? step : -step), 0, 1000);
    app::invalidate(Refresh::Partial);
  }

 private:
  uint32_t target() const { return (uint64_t)bookSize() * pm_ / 1000; }
  int pm_;
};
View *newJumpView() { return new JumpView(); }

// =====================================================================
// 关于本机
// =====================================================================
class InfoView : public MenuView {
 public:
  InfoView() : MenuView("关于本机") {
    SdSession sd;
    if (sd.ok) {
      char b[48];
      snprintf(b, sizeof(b), "%.1f GB，剩 %.1f GB", SD_MMC.totalBytes() / 1073741824.0,
               (SD_MMC.totalBytes() - SD_MMC.usedBytes()) / 1073741824.0);
      card_ = b;
    } else {
      card_ = "没有卡";
    }
  }
  const char *name() const override { return "info"; }
 protected:
  void build() override {
    const SysState &s = app::sys();
    const app::SleepStat &st = app::sleepStat();
    char b[96];
    auto line = [this](const String &k, const String &v) {
      add(k, v, [k, v] { app::toast(k, v, 4000); });
    };
    line("固件", String(FW_NAME " " FW_VERSION "（" __DATE__ "）"));
    line("屏幕", gfx::d().name());
    snprintf(b, sizeof(b), "%.2f V，%d%%，%s", s.bat.mv / 1000.0, s.bat.soc, s.usb ? "插着 USB" : "用电池");
    line("电池", s.bat.ok ? String(b) : String("读不到电量计"));
    snprintf(b, sizeof(b), "%04d-%02d-%02d %02d:%02d%s", s.now.year, s.now.month, s.now.day, s.now.hour, s.now.minute,
             s.timeOk ? "" : "（未对时）");
    line("时间", s.timeOk ? b : "未对时");
    line("TF 卡", card_);
    auto &cfg = settings();
    line("正文字体", cfg.fontFamily.length() ? fontFamilyLabel(cfg.fontFamily) + " " + String(cfg.fontSize) + " 像素"
                                          : String("系统点阵 16"));
    auto onboard = boardFont();
    line("板载字库", onboard ? String("霞鹜文楷 ") + onboard->size : String("未安装"));
    if (bookIsOpen()) line("书", bookTitle() + "（" + bookInfo() + "，" + String(bookChapters().size()) + " 章）");
    snprintf(b, sizeof(b), "PSRAM 空 %.1f MB，内部 %u KB", heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1048576.0,
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
    line("内存", b);
    uint32_t up = millis() / 1000;
    snprintf(b, sizeof(b), "开机 %luh%02lum，浅睡 %.0f%%，深睡醒 %lu 次", (unsigned long)(up / 3600),
             (unsigned long)(up / 60 % 60), up ? st.msAsleep / 10.0 / up : 0.0, (unsigned long)st.deepWakes);
    line("运行", b);
    line("姿态", String(poseName(app::pose())) + (settings().calibrated ? "，已校准" : "，默认轴向"));
  }

 private:
  String card_;
};
View *newInfoView() { return new InfoView(); }

// =====================================================================
// 姿态校准：两步，按菜单键确认，结果存 NVS
// =====================================================================
class CalView : public View {
 public:
  const char *name() const override { return "calibrate"; }
  bool acceptsPose() const override { return false; }
  uint32_t idleMs() const override { return 60000; }
  void draw() override {
    const int W = gfx::W();
    ui::frame("姿态校准", step_ == 1 ? "拿稳后按菜单继续  ·  长按菜单取消" : "拿稳后按菜单保存  ·  长按菜单取消", step_ == 1 ? "1 / 2" : "2 / 2");
    const int top = ui::bodyTop(), bot = ui::bodyBottom();
    const int midY = (top + bot) / 2;
    auto &d = gfx::d();
    // 设备姿态示意图
    const int dw = step_ == 1 ? P(42) : P(64), dh = step_ == 1 ? P(64) : P(42);
    const int dx = W / 2 - dw / 2, dy = midY - P(18) - dh;
    gfx::shadowCard(dx, dy, dw, dh, max(3, P(4)), max(1, P(2)), max(1, P(1)));
    d.drawRoundRect(dx + P(4), dy + P(4), dw - 2 * P(4), dh - 2 * P(4), max(2, P(2)), EPD_BLACK);
    if (step_ == 1) {
      // 按键在右，Type-C 接口朝下
      d.fillRoundRect(dx + dw - max(2, P(2)), dy + P(14), P(4), P(22), 1, EPD_BLACK);
      d.fillRect(W / 2 - P(4), dy + dh - P(2), P(8), P(3), EPD_BLACK);
    } else {
      // 按键朝上
      d.fillRoundRect(W / 2 - P(11), dy - max(2, P(2)), P(22), P(4), 1, EPD_BLACK);
    }
    // 朝上箭头
    int ay = dy - P(10);
    d.drawFastVLine(W / 2, ay - P(10), P(10), EPD_BLACK);
    d.fillTriangle(W / 2, ay - P(12), W / 2 - P(4), ay - P(6), W / 2 + P(4), ay - P(6), EPD_BLACK);

    int y = ui::paragraph(W / 2, midY + P(14),
                          step_ == 1 ? "竖直握持，按键在右，Type-C 接口朝下" : "横向立起，按键朝上", Font::Ui,
                          W - 2 * M - 2 * ui::pad(), 3);
    if (msg_.length()) ui::paragraph(W / 2, y + P(10), msg_, Font::Small, W - 2 * M - 2 * ui::pad(), 2);
  }
  void onKey(Key k, Press p) override {
    if (k != Key::Menu) return;
    if (p == Press::Long) { app::pop(); return; }
    if (p != Press::Short) return;
    float g[3];
    motionRaw(g);
    int ax = 0;
    for (int i = 1; i < 3; i++)
      if (fabsf(g[i]) > fabsf(g[ax])) ax = i;
    int sign = g[ax] >= 0 ? 1 : -1;
    Serial.printf("[校准] X %+.2f  Y %+.2f  Z %+.2f → 轴 %c%c\n", g[0], g[1], g[2], sign > 0 ? '+' : '-', "XYZ"[ax]);
    if (fabsf(g[ax]) < 0.75f) { msg_ = "没有拿正（要竖直立着，别斜），再按一次"; app::invalidate(); return; }
    if (step_ == 1) {
      top_ = ax;
      topSign_ = sign;
      step_ = 2;
      msg_ = "";
      app::invalidate();
      return;
    }
    if (ax == top_) { msg_ = "两次方向一样，没有转过去"; app::invalidate(); return; }
    Settings &s = settings();
    s.calibrated = true;
    s.axTop = top_; s.sgTop = topSign_; s.axKey = ax; s.sgKey = sign;
    settingsSave();
    motionSetAxes(top_, topSign_, ax, sign);
    Serial.printf("[校准] 完成：上方 = %c%c，按键方向 = %c%c\n", topSign_ > 0 ? '+' : '-', "XYZ"[top_],
                  sign > 0 ? '+' : '-', "XYZ"[ax]);
    app::pop();
    app::toast("姿态校准完成");
  }

 private:
  int step_ = 1, top_ = 0, topSign_ = 1;
  String msg_;
};
View *newCalView() { return new CalView(); }

// =====================================================================
// 关机画面
// =====================================================================
// 关机时间、电量
static String shutdownWhen() {
  const SysState &s = app::sys();
  char buf[64];
  String t;
  if (s.timeOk) {
    snprintf(buf, sizeof(buf), "%d月%d日 %02d:%02d 关机", s.now.month, s.now.day, s.now.hour, s.now.minute);
    t = buf;
  } else {
    t = "关机";
  }
  if (s.bat.ok) t += "　电量 " + String(s.bat.soc) + "%";
  return t;
}

// 读到哪本书；太长时只截书名，百分比留着。没读过书返回空
static String shutdownBook(int maxW) {
  String last = libraryLastPath();
  int pm = progressPermille(last);
  if (pm < 0) return "";
  String tail = "》读到 " + String(pm / 10) + "%";
  int room = maxW - gfx::textW("《" + tail, Font::Small);
  return "《" + gfx::fit(titleFromPath(last), Font::Small, room) + tail;
}

void drawShutdownScreen(const char *reason) {
  const int W = gfx::W(), H = gfx::H();
  // 4.26 寸屏：水墨山水（app/art/shutdown.jpg，tools/art_from_image.py 转的），留白处写三行字
  const bool land = W == ART_LAND_W && H == ART_LAND_H, port = W == ART_PORT_W && H == ART_PORT_H;
  if (land || port) {
    gfx::d().drawBitmap(0, 0, land ? ART_LAND : ART_PORT, W, H, EPD_BLACK);
    const int bx = P(14), maxX = land ? ART_LAND_TEXT_X1 : ART_PORT_TEXT_X1;
    const int x = bx + P(9), maxW = maxX - x - P(10);
    const int step = gfx::lineH(Font::Small) + P(2);
    const int y0 = (land ? ART_LAND_TEXT_Y : ART_PORT_TEXT_Y);
    int y = y0 + gfx::ascent(Font::Small) + P(1);
    String l1 = reason ? String(reason) : String("已关机");
    int barH = min(H - y0 - P(5), step * 3 + P(6));
    gfx::d().fillRoundRect(bx, y0 + 1, max(2, P(2)), barH, 1, EPD_BLACK);
    int w1 = gfx::badge(x, y, l1, Font::Small, true);
    String hint = reason ? "充上电后长按电源键 3 秒开机" : "长按电源键 3 秒开机";
    gfx::text(x + w1 + P(8), y, gfx::fit(hint, Font::Small, maxW - w1 - P(8)), Font::Small);
    y += P(6);
    gfx::dottedHLine(x, y, maxW, max(2, P(2)));
    y += P(3) + gfx::ascent(Font::Small);
    gfx::text(x, y, gfx::fit(shutdownWhen(), Font::Small, maxW), Font::Small);
    y += step;
    String bk = shutdownBook(maxW);
    if (bk.length()) gfx::text(x, y, bk, Font::Small);
    return;
  }
  // 其他屏（4.2 寸测试屏）：精致卡片版
  const SysState &s = app::sys();
  char buf[96];
  gfx::drawRoundFrame(P(8), P(8), W - P(16), H - P(16), P(4), 1);
  gfx::drawRoundFrame(P(11), P(11), W - P(22), H - P(22), P(3), 1);

  int cy = H / 2 - P(28);
  int r = P(14), ix = W / 2, iy = cy - P(30);  // 电源键图标
  for (int k = 0; k < max(1, P(2)); k++) gfx::d().drawCircle(ix, iy, r - k, EPD_BLACK);
  gfx::d().fillRect(ix - P(4), iy - r - 2, P(8), r, EPD_WHITE);
  gfx::d().fillRect(ix - P(1), iy - r - 2, P(3), r + 2, EPD_BLACK);
  gfx::textCenterBold(W / 2, cy + P(10) + gfx::ascent(Font::Ui) / 2, reason ? reason : "已关机");
  gfx::textCenter(W / 2, cy + P(36) + gfx::ascent(Font::Ui) / 2, reason ? "充上电后长按电源键 3 秒开机" : "长按电源键 3 秒开机", Font::Small);

  String last = libraryLastPath();
  int pm = progressPermille(last);
  if (pm >= 0) {
    String t = "《" + titleFromPath(last) + "》读到 " + String(pm / 10) + "%";
    gfx::textCenter(W / 2, H - P(62), gfx::fit(t, Font::Ui, W - P(40)));
  }
  if (s.timeOk) snprintf(buf, sizeof(buf), "%d月%d日 %02d:%02d 关机", s.now.month, s.now.day, s.now.hour, s.now.minute);
  else snprintf(buf, sizeof(buf), "关机");
  if (s.bat.ok) {
    size_t l = strlen(buf);
    snprintf(buf + l, sizeof(buf) - l, "　电量 %d%%", s.bat.soc);
  }
  gfx::textCenter(W / 2, H - P(36), buf, Font::Small);
}
