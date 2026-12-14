// 菜单、书库、目录
#include <algorithm>

#include "core/ota.h"
#include "core/settings.h"
#include "book_transfer.h"
#include "gfx.h"
#include "list_view.h"
#include "menu_logic.h"
#include "toc_index.h"
#include "net/update.h"
#include "net/wifi.h"
#include "reader/controller.h"
#include "reader/library.h"
#include "text/font.h"
#include "views.h"
#include "voice/tts.h"
#include "widgets.h"

static String onOff(bool b) { return b ? "开" : "关"; }
static String pct(int permille) {
  char b[12];
  snprintf(b, sizeof(b), "%d.%d%%", permille / 10, permille % 10);
  return b;
}

// =====================================================================
// 阅读时按菜单键
// =====================================================================
static void startVoice() {
  if (!settings().ttsVolume) { app::toast("当前已静音", "请先在朗读设置中调高音量"); return; }
  String why;
  if (!tts::ready(&why)) {
    app::toast("还开始不了朗读", why, 3000);
    return;
  }
  if (!tts::start(bookOffset())) {
    app::toast("朗读开不了", tts::lastError(), 3500);
    return;
  }
  app::popToRoot(Refresh::Full);  // 回到正文，跟着朗读自动翻页
}

using Labels = std::vector<String>;

template <class T> static int indexOf(const std::vector<T> &v, const T &x) {
  auto it = std::find(v.begin(), v.end(), x);
  return it == v.end() ? -1 : int(it - v.begin());
}
static String modelName(const String &m) { return m == TTS_MODEL_FLASH ? "百炼 Flash" : "Edge"; }
static String fontName(const String &f) {
  if (!f.length()) return "系统点阵";
  return (f == "board28" || f == "board24") ? String("板载文楷") : String("TF · ") + fontFamilyLabel(f);
}
static String fontStatus() {
  auto &s = settings();
  return fontName(s.fontFamily) + " " + String(s.fontFamily.length() ? s.fontSize : 16);
}
static String rate(float v) {
  String str(v, 2);
  if (str.endsWith("0")) str.remove(str.length()-1);
  return str + " 倍";
}
static void toggle(bool &flag) {
  flag = !flag;
  settingsSave();
}
static void openReading() { app::push(newReadingSettings()); }
static void openVoice() { app::push(newVoiceSettings()); }
static void openSystem() { app::push(newSystemSettings()); }

static void openBookInfo();

class ReaderMenu : public MenuView {
  int chapters_=-1;
 public:
  ReaderMenu() : MenuView("阅读菜单") {}
  const char *name() const override { return "reader-menu"; }
 protected:
  void build() override {
    auto &s = settings();
    // 从设置返回时，先按新字体和行距分页，再显示页码及按页合并的目录数。
    if (chapters_<0 || !bookPaginatedWith(reader::layout())) {
      reader::ensureLayout();
      chapters_=tocCount();
    }
    int n = chapters_;
    add("书库", bookTitle(), [] { app::push(newLibraryView()); });
    add("目录", n ? String(n) + " 章" : String("无目录"), [n] {
      if (n) app::push(newTocView());
      else app::toast("没有章节目录", "可按页码跳转");
    });
    if (n >= toc::quickThreshold)
      add("快速找章", "按范围", [] { app::push(newTocView(true)); });
    if (bookPageCount())
      add("跳转进度", String(bookPage()+1) + " / " + bookPageCount() + " 页",
          [] { app::push(newJumpView()); });
    add("本书信息", pct(bookPermille()), openBookInfo);
    add("阅读设置", fontStatus(), openReading);
    if (tts::active()) {
      add(tts::paused() ? "继续朗读" : "暂停朗读", tts::statusText(),
          [] { tts::togglePause(); app::popToRoot(Refresh::Full); });
      add("停止朗读", "",
          [] { tts::stop(); app::popToRoot(Refresh::Full); });
    } else {
      String why;
      bool ready = tts::ready(&why);
      String status = ready ? String("从本页开始") : why;
      if (!s.ttsVolume) status = "已静音";
      add("语音朗读", status, startVoice);
    }
    add("朗读设置", modelName(s.ttsModel) + " · " + rate(s.ttsSpeed), openVoice);
    add("系统设置", "", openSystem);
    add("切到桌面", "", [] { app::enterDesk(); });
  }
};
View *newReaderMenu() { return new ReaderMenu(); }

class DeskMenu : public MenuView {
 public:
  DeskMenu() : MenuView("桌面菜单") {}
  const char *name() const override { return "desk-menu"; }
 protected:
  void build() override {
    String last = libraryLastPath();
    int p = bookIsOpen() && bookPath()==last ? bookPermille() : progressPermille(last);
    add("继续阅读", titleFromPath(last) + (p >= 0 ? "  " + pct(p) : String("")), [] { app::enterReading(); });
    add("书库", "", [] { app::push(newLibraryView()); });
    add("阅读设置", fontStatus(), openReading);
    add("朗读设置", modelName(settings().ttsModel) + " · " + rate(settings().ttsSpeed), openVoice);
    add("系统设置", "", openSystem);
  }
};
View *newDeskMenu() { return new DeskMenu(); }

// 确认字体后才加载。切换失败时恢复偏好，不覆盖之前的选择。
static bool stopForLayout() {
  if (tts::stop()) return true;
  app::toast("朗读正在停止", "请稍后重试");
  return false;
}

// 阅读页、书库操作菜单和详情页共用同一个默认取消的确认框。
static void confirmBookDelete(const BookSelection &target, const String &title,
                              std::function<void()> returnToShelf) {
  const String name = gfx::fit(title, Font::Ui, gfx::W() - gfx::px(80));
  const uint32_t revision = bookTransfer::revision();
  app::push(newConfirmView("删除《" + name + "》？",
      "将永久删除原文件、缓存和阅读进度。" + target.path, [target, revision, returnToShelf] {
    if (revision != bookTransfer::revision()) {
      app::toast("书库已更新", "请重新选择要删除的书");
      return;
    }
    if (target.current && !stopForLayout()) return;
    if (!bookDeleteSelected(target)) {
      app::toast("删除失败", bookError(), 3500);
      return;
    }
    const String warning = bookError();
    if (target.current && app::rootIsReader()) {
      // 原阅读页已失效，不能让返回键再回到这本书。
      app::enterDesk();
      app::push(newDeskMenu());
      app::push(newLibraryView());
    } else if (returnToShelf) {
      returnToShelf();
    }
    app::toast("已删除本书", warning, warning.length() ? 3500 : 1500);
  }));
}

class BookInfoView final : public MenuView {
 public:
  BookInfoView(const BookSelection &target, const BookDetails &info, std::function<void()> done)
      : MenuView("本书信息"), target_(target), info_(info), done_(done) {}
  const char *name() const override { return "book-info"; }

 protected:
  void build() override {
    const String &path = target_.path;
    const bool builtin = path == BUILTIN_PATH;
    auto field = [this](const String &label, const String &value) {
      add(label, value, [label, value] { app::toast(label, value, 4500); });
    };
    field("书名", info_.title);
    field("作者", info_.author.length() ? info_.author : String("未知"));
    String lower = path;
    lower.toLowerCase();
    field("格式", builtin ? "内置文章" : lower.endsWith(".epub") ? "EPUB" : "TXT");
    const uint32_t bytes = target_.source.size;
    field("文件大小", bytes < 1024 ? String(bytes) + " B" :
          bytes < 1048576 ? String(bytes / 1024.0, 1) + " KB" : String(bytes / 1048576.0, 1) + " MB");
    const uint32_t chars = info_.characters;
    field("正文字数", chars == UINT32_MAX ? String("读取失败") : String(chars) + " 字");
    const int chapters = info_.chapters;
    field("目录", chapters ? String(chapters) + " 章" : String("无目录"));
    int page = target_.current ? bookPage() + 1 : info_.page;
    int pm = target_.current ? bookPermille() : info_.permille;
    field("页码", String(page) + " / " + info_.pages + " 页");
    field("阅读进度", pm < 0 ? String("未读") : pct(pm));
    if (builtin) return;
    field("文件路径", path);
    add("删除本书", "需确认", [this] {
      confirmBookDelete(target_, info_.title, done_);
    });
  }
 private:
  BookSelection target_;
  BookDetails info_;
  std::function<void()> done_;
};

static void showBookInfo(const BookSelection &target, std::function<void()> done = nullptr) {
  if (!target.current) app::busy("正在读取书籍信息…");
  BookDetails info;
  if (!reader::describeBook(target, info)) {
    app::toast("无法查看信息", bookError(), 3000);
    return;
  }
  if (target.current) info.chapters = tocCount();
  app::push(new BookInfoView(target, info, done));
}

static void openBookInfo() {
  BookSelection target;
  if (bookSelect(bookPath(), target)) showBookInfo(target);
  else app::toast("无法查看信息", bookError());
}

class BookActionsView final : public MenuView {
 public:
  BookActionsView(const String &path, std::function<void()> refresh)
      : MenuView("书籍操作"), name_(titleFromPath(path)), refresh_(refresh) {
    if (!bookSelect(path, target_)) error_ = bookError();
  }
  const char *name() const override { return "book-actions"; }
 protected:
  void build() override {
    add("查看信息", name_, [this] {
      if (!ready()) return;
      showBookInfo(target_, [this] {
        app::pop();  // 详情页
        afterDelete();
      });
    });
    if (target_.path != BUILTIN_PATH) {
      add("删除本书", "需确认", [this] {
        if (ready()) confirmBookDelete(target_, name_, [this] { afterDelete(); });
      });
    }
    add("返回书库", "", [] { app::pop(); });
    add("返回上一级", "", [] { app::pop(); app::pop(); });
  }
 private:
  bool ready() const {
    if (error_.length()) { app::toast("无法读取书籍", error_); return false; }
    if (revision_ == bookTransfer::revision()) return true;
    app::toast("书库已更新", "请返回书库重新选择");
    return false;
  }
  void afterDelete() {
    auto refresh = refresh_;
    app::pop();  // 操作菜单
    refresh();
  }
  BookSelection target_;
  String name_, error_;
  std::function<void()> refresh_;
  uint32_t revision_ = bookTransfer::revision();
};

View *newBookActionsView(const String &path, std::function<void()> refreshShelf) {
  return new BookActionsView(path, refreshShelf);
}

static void applyFace(String family, int size) {
  if (family.length()) {
    auto sizes = fontSizes(family);
    if (sizes.empty()) { app::toast("找不到字库", "请检查 TF 卡"); return; }
    int target = size;
    size = sizes.front();
    for (int v : sizes) if (abs(v-target) < abs(size-target)) size = v;
  }
  if (!stopForLayout()) return;
  auto &s = settings();
  String old = s.fontFamily;
  int oldSize = s.fontSize;
  if (family.length()) app::busy("正在加载字库…");
  s.fontFamily = family;
  s.fontSize = size;
  if (!reader::applyFont() || s.fontFamily != family || (family.length() && s.fontSize != size)) {
    s.fontFamily = old;
    s.fontSize = oldSize;
    reader::applyFont();
    app::toast("未能切换字体", "请检查字库文件和剩余内存");
    return;
  }
  settingsSave();
}

class ReadingSettings : public MenuView {
 public:
  ReadingSettings() : MenuView("阅读设置") { fontScan(); }
  const char *name() const override { return "reading-settings"; }
 protected:
  void build() override {
    auto &s = settings();
    auto sizes = fontSizes(s.fontFamily);
    int px = s.fontFamily.length() ? s.fontSize : 16;
    bool fixed = sizes.size() < 2;
    add("字号", String(px) + (fixed ? " 像素 · 固定" : " 像素"),
        [this, sizes, px] {
          if (sizes.size() < 2) { app::toast("字号固定", "请先选择其他字体"); return; }
          Labels labels;
          for (int v : sizes) labels.push_back(String(v) + " 像素");
          choose("字号选择", labels, indexOf(sizes, px), [sizes](int i) { applyFace(settings().fontFamily, sizes[i]); });
        });
    add("字体", fontName(s.fontFamily), [this] {
      auto families = fontFamilies();
      families.push_back("");
      Labels labels, notes;
      for (auto &f : families) {
        labels.push_back(fontName(f));
        auto sizes = fontSizes(f);
        if (!f.length()) notes.push_back("16 像素");
        else if (sizes.size() == 1) notes.push_back(String(sizes.front()) + " 像素");
        else if (sizes.size()) notes.push_back(String(sizes.front()) + " 至 " + sizes.back() + " 像素");
        else notes.push_back("");
      }
      choose("正文字体", labels, indexOf(families, settings().fontFamily),
             [families](int i) { applyFace(families[i], settings().fontSize); }, notes);
    });
    add("行距", lineSpacingName(s.lineSpacing), [this] {
      choose("行距", {"紧凑", "标准", "宽松"}, settings().lineSpacing,
             [](int i) { if (stopForLayout()) { settings().lineSpacing = i; settingsSave(); } },
             {"1.3 倍","1.5 倍","1.8 倍"});
    });
    add("页边距", marginName(s.margin), [this] {
      choose("页边距", {"窄", "标准", "宽"}, settings().margin,
             [](int i) { if (stopForLayout()) { settings().margin = i; settingsSave(); } });
    });
    add("全刷间隔", "每 " + String(s.fullEvery) + " 页", [this] {
      std::vector<int> steps{1,3,6,10,20};
      int v = settings().fullEvery;
      if (indexOf(steps,v)<0) { steps.push_back(v); std::sort(steps.begin(),steps.end()); }
      Labels labels;
      for (int x : steps) labels.push_back("每 " + String(x) + " 页");
      choose("全刷间隔", labels, indexOf(steps,v), [steps](int i) { settings().fullEvery = steps[i]; settingsSave(); });
    });
    add("双击背面翻页", onOff(s.tapTurn), [] { toggle(settings().tapTurn); });
  }
};
View *newReadingSettings() { return new ReadingSettings(); }

static bool wifiAllowed() {
  if (settings().wifiOn) return true;
  app::toast("Wi-Fi 已关闭", "请在系统设置的「Wi-Fi 设置」中开启");
  return false;
}
static void transfer() {
  if (!settings().wifiOn) { app::push(newWifiMenu()); return; }
  if (net::busy()) { app::toast("网络正在使用", "请结束朗读或等待联网任务完成"); return; }
  app::busy("正在启动无线传输…");
  app::push(newTransferView());
}

class VoiceSettings : public MenuView {
 public:
  VoiceSettings() : MenuView("朗读设置") {}
  const char *name() const override { return "voice-settings"; }
 protected:
  void build() override {
    auto &s = settings();
    bool flash = s.ttsModel == TTS_MODEL_FLASH;
    add("音色", tts::voiceLabel(s.ttsModel,s.ttsVoice), [this] {
      auto &s = settings();
      Labels voices;
      int active = -1;
      for (int i=0; i<tts::voiceCount(s.ttsModel); ++i) {
        String name = tts::voiceName(s.ttsModel,i);
        voices.push_back(tts::voiceLabel(s.ttsModel,name));
        if (s.ttsVoice == name) active = i;
      }
      choose("朗读音色", voices, active, [](int i) {
        auto &s = settings();
        s.ttsVoice = tts::voiceName(s.ttsModel,i);
        tts::setVoice(s.ttsVoice);
        settingsSave();
      });
    });
    add("语速", rate(s.ttsSpeed), [this] {
      std::vector<int> steps{50,75,100,125,150,175,200};
      int v = lroundf(settings().ttsSpeed*100);
      if (indexOf(steps,v)<0) { steps.push_back(v); std::sort(steps.begin(),steps.end()); }
      Labels labels;
      for (int x : steps) labels.push_back(rate(x/100.f));
      choose("语速", labels, indexOf(steps,v), [steps](int i) {
        settings().ttsSpeed = steps[i]/100.f;
        tts::setSpeed(settings().ttsSpeed);
        settingsSave();
      });
    });
    add("音量", String(s.ttsVolume) + "%", [this] {
      std::vector<int> steps;
      int v = settings().ttsVolume;
      for (int i=0; i<=100; i+=10) steps.push_back(i);
      if (v%10) { steps.push_back(v); std::sort(steps.begin(),steps.end()); }
      Labels labels;
      for (int x : steps) labels.push_back(String(x) + "%");
      choose("音量", labels, indexOf(steps,v), [steps](int i) {
        settings().ttsVolume = steps[i];
        tts::setVolume(steps[i]);
        settingsSave();
      });
    });
    add("试听一段", flash ? "按量计费" : "联网试听", [] {
      String why;
      if (tts::active() || net::busy()) { app::toast("暂时无法试听", "请先结束朗读或等待联网任务完成"); return; }
      if (!settings().ttsVolume) { app::toast("当前已静音", "请先调高音量"); return; }
      if (!tts::ready(&why)) { app::toast("暂时无法试听", why); return; }
      app::busy("正在连接 Wi-Fi…");
      if (!tts::say("你好，这是朗读试听。愿你享受每一段阅读时光。")) app::toast("试听失败", tts::lastError());
    });
    add("自动翻页", onOff(s.ttsAutoPage), [] { toggle(settings().ttsAutoPage); });
    add("双击暂停/继续", onOff(s.ttsTapPause), [] { toggle(settings().ttsTapPause); });
    add("朗读服务", modelName(s.ttsModel), [this] {
      Labels models, hints;
      int active = -1;
      for (int i=0; i<tts::modelCount(); ++i) {
        String id = tts::modelId(i);
        models.push_back(modelName(id));
        hints.push_back(id == TTS_MODEL_EDGE ? String("无需密钥") : String("按量计费"));
        if (settings().ttsModel == id) active = i;
      }
      choose("朗读服务", models, active, [](int i) {
        Settings &s = settings();
        s.ttsModel = tts::modelId(i);
        s.ttsVoice = tts::defaultVoice(s.ttsModel);
        tts::setModel(s.ttsModel, s.ttsWs);
        tts::setVoice(s.ttsVoice);
        settingsSave();
      }, hints);
    });
    if (flash) {
      String state = !s.ttsWs.length() && !s.ttsKey.length() ? "未配置" : !s.ttsWs.length() ? "缺业务空间" :
                     !s.ttsKey.length() ? "缺密钥" : "已配置";
      add("百炼账号", state, transfer);
    }
  }
};
View *newVoiceSettings() { return new VoiceSettings(); }

class WifiMenu : public MenuView {
 public:
  WifiMenu() : MenuView("Wi-Fi 设置") {}
  const char *name() const override { return "wifi-menu"; }
 protected:
  void build() override {
    bool enabled = settings().wifiOn, saved = net::hasCredentials();
    add("Wi-Fi", onOff(enabled), [] {
      if (settings().wifiOn && net::busy()) {
        app::toast("网络正在使用", tts::active() ? "请先停止朗读，再关闭 Wi-Fi" : "任务完成后可关闭");
        return;
      }
      toggle(settings().wifiOn);
      if (!settings().wifiOn) net::off();
    });
    if (enabled) add(saved ? "更换网络" : "连接网络", saved ? net::savedSsid() : String("未配网"), [] {
          if (!wifiAllowed()) return;
          if (net::busy()) { app::toast("网络正在使用", "请先结束朗读或等待联网任务完成"); return; }
          app::busy("正在启动热点…");
          app::push(newWifiSetupView());
        });
    if (saved) add("忘记网络", "", [] {
      if (net::busy()) { app::toast("网络正在使用"); return; }
      app::push(newConfirmView("忘记当前网络？", "将清除保存的密码。下次使用时需要重新配网。", [] {
        net::forget();
        app::toast("已忘记网络");
      }));
    });
  }
};
View *newWifiMenu() { return new WifiMenu(); }

// =====================================================================
// 检查新版本：只有点了才联网查；查到新版本先问，按确定才下载安装
// =====================================================================
static void installUpdate(const net::FwInfo &fw) {
  const SysState &s = app::sys();
  if (!s.usb && s.bat.ok && s.bat.soc < 30) {  // 下载、写 flash 要一分钟左右，中途没电会白下
    app::toast("电量不足", "充到 30% 以上或插上 USB 再升级", 3000);
    return;
  }
  ota::confirm("开始联网升级");  // 试运行中不能开始下一次升级（esp_ota_begin 会拒绝）
  app::busy("正在连接…");
  String why;
  if (!net::connect(15000, &why)) {
    net::off();
    app::toast("连不上 Wi-Fi", why, 3000);
    return;
  }
  setCpuFrequencyMhz(240);
  int shown = -1;
  bool ok = net::fwInstall(fw, [&shown](int p) {
    if (p / 10 == shown) return;  // 每 10% 局刷一次，刷屏太勤会拖慢下载
    shown = p / 10;
    char b[40];
    snprintf(b, sizeof(b), "正在下载新固件 %d%%", p);
    app::busy(b);
  }, &why);
  net::off();
  setCpuFrequencyMhz(CPU_MHZ);
  if (!ok) {
    app::toast("升级失败", why + "，还是原来的固件", 3000);
    return;
  }
  reader::flushProgress();
  app::busy("升级完成，正在重启…");
  delay(500);
  ESP.restart();  // 软件重启：PWR_HOLD 的保持不会丢；新固件先试运行（core/ota.h）
}

static void checkUpdate() {
  if (!wifiAllowed()) return;
  if (!net::hasCredentials()) { app::toast("还没配网", "请在「Wi-Fi 设置」中连接网络"); return; }
  if (net::busy()) { app::toast("Wi-Fi 正忙", "过一会儿再试"); return; }
  app::busy("正在检查新版本…");
  String why;
  net::FwInfo fw;
  int r = net::connect(15000, &why) ? net::fwCheck(fw, &why) : -1;
  net::off();  // 先断开：用户考虑要不要装的时候不耗电，装的时候再连
  if (r < 0) { app::toast("检查失败", why, 3000); return; }
  if (r == 0) { app::toast("已是最新版本", "当前 " FW_VERSION); return; }
  String body = "当前 " FW_VERSION "。" + (fw.notes.length() ? fw.notes : String("（没有更新说明）"));
  app::push(newConfirmView("发现新版本 " + fw.version, body, [fw] { installUpdate(fw); }));
}

// =====================================================================
// 系统设置
// =====================================================================
class SyncLogView : public MenuView {
 public:
  SyncLogView() : MenuView("联网校时记录") {}
  const char *name() const override { return "sync-log"; }
 protected:
  void build() override {
    for (int i = 0; i < net::syncCount(); ++i) {
      String stamp = net::syncStamp(i), adjustment = net::syncCorrection(i);
      add(stamp, adjustment,
          [stamp, adjustment] { app::toast(stamp, "修正 " + adjustment); });
    }
  }
};

static String currentTime() {
  const auto &s = app::sys();
  if (!s.timeOk) return "未对时";
  char b[24];
  snprintf(b, sizeof(b), "%02d-%02d %02d:%02d", s.now.month, s.now.day, s.now.hour, s.now.minute);
  return b;
}

static String sleepLabel(int minutes) { return minutes ? String(minutes) + " 分钟" : String("关闭"); }
static String hourLabel(int hr) { return String(hr < 10 ? "0" : "") + hr + ":00"; }

class TimeSettings : public MenuView {
 public:
  TimeSettings() : MenuView("日期与时间") {}
  const char *name() const override { return "time-settings"; }
 protected:
  void pickHour(bool start) {
    auto &s = settings();
    int other = start ? s.nightEnd : s.nightStart;
    int current = start ? s.nightStart : s.nightEnd;
    Labels labels;
    std::vector<int> hours;
    int hr = menu::hour(23, 1, other);
    for (int i=0; i<23; ++i) {
      labels.push_back(hourLabel(hr));
      hours.push_back(hr);
      hr = menu::hour(hr, 1, other);
    }
    choose(start ? "夜间开始" : "夜间结束", labels, indexOf(hours, current), [hours, start](int i) {
      (start ? settings().nightStart : settings().nightEnd) = hours[i];
      settingsSave();
    });
  }
  void build() override {
    auto &s=settings();
    bool available = s.wifiOn && net::hasCredentials();
    String need=s.wifiOn ? "未配网" : "Wi-Fi 已关闭";
    add("现在联网对时", available ? String("北京时间") : need, [] {
      if (!wifiAllowed()) return;
      if (!net::hasCredentials()) { app::toast("还没配网", "请在「Wi-Fi 设置」中连接网络"); return; }
      if (net::busy()) { app::toast("网络正在使用", "请稍后重试"); return; }
      app::busy("正在联网对时…");
      String why;
      if (net::syncNow(&why)) app::toast("时间已校准", net::syncStamp() + "  " + net::syncCorrection());
      else app::toast("对时失败", why, 3000);
    });
    add("每天自动对时", s.autoTime && !available ? String("开 · ")+need : onOff(s.autoTime), [] { toggle(settings().autoTime); });
    add("校时记录", net::syncCount() ? net::syncStamp() : String("暂无"), [] {
      if (net::syncCount()) app::push(new SyncLogView());
      else app::toast("暂无校时记录", "可选择「现在联网对时」");
    });
    if (!s.deepSleepMin) return;  // 关闭深睡后，桌面不会定时唤醒刷新。
    const Labels modes{"标准", "快速", "夜间"};
    const Labels notes{"每 10 分钟","每 5 分钟","夜间每 30 分钟"};
    int mode = s.deskMode < 3 ? s.deskMode : 0;
    add("休眠时钟刷新", modes[mode], [this, modes, notes, mode] {
      choose("休眠时钟刷新", modes, mode, [](int i) { settings().deskMode = i; settingsSave(); }, notes);
    });
    if (mode == 2) {
      add("夜间开始", hourLabel(s.nightStart), [this] { pickHour(true); });
      add("夜间结束", hourLabel(s.nightEnd), [this] { pickHour(false); });
    }
  }
};

class DeviceSettings : public MenuView {
 public:
  DeviceSettings() : MenuView("设备与维护") {}
  const char *name() const override { return "device-settings"; }
 protected:
  void build() override {
    add("关于本机", FW_VERSION, [] { app::push(newInfoView()); });
    add("检查新版本", "", checkUpdate);
    add("姿态校准", settings().calibrated ? "已校准" : "默认", [] { app::push(newCalView()); });
    add("清除阅读缓存", "", [] {
      app::push(newConfirmView("清除阅读缓存？", "保留书籍和进度。下次打开时需要重新导入、排版。", [] {
        int n = reader::clearCache();
        if (n < 0) app::toast("清理或重新导入失败", reader::openError());
        else app::toast("阅读缓存已清除", String(n) + " 个文件");
      }));
    });
    add("恢复默认设置", "", [] {
      app::push(newConfirmView("恢复默认设置？", "保留阅读进度、网络、朗读密钥和姿态校准。", [] {
        if (!stopForLayout()) return;
        settingsReset();
        app::applySettings();
        reader::applyFont();
        app::toast("已恢复默认设置");
      }));
    });
  }
};

class SystemSettings : public MenuView {
 public:
  SystemSettings() : MenuView("系统设置") {}
  const char *name() const override { return "system-settings"; }
  // 仅当时间那一行发生变化时刷新。
  void onTick() override {
    const auto &sys=app::sys();
    int minute=sys.timeOk ? sys.now.hour*60+sys.now.minute : -1;
    if (minute==minute_ || clockRow_>=items_.size()) return;
    minute_=minute;
    auto &value=items_[clockRow_].value;
    String now=currentTime();
    if (value!=now) {
      value=now;
      app::invalidate(Refresh::Partial);
    }
  }
 protected:
  void build() override {
    auto &s=settings();
    bool saved=net::hasCredentials();
    add("Wi-Fi 设置", !s.wifiOn ? "已关闭" : saved ? "已配网" : "未配网",
        [] { app::push(newWifiMenu()); },ink::Icon::Network);
    add("无线传输", !s.wifiOn ? "去开启 Wi-Fi" : saved ? "传书与升级" : "设备热点",
        transfer,ink::Icon::Transfer);
    clockRow_=items_.size();
    add("日期与时间", currentTime(), [] { app::push(new TimeSettings()); },ink::Icon::Time);
    add("自动深睡", sleepLabel(s.deepSleepMin), [this] {
      int current=settings().deepSleepMin;
      auto times=menu::sleepTimes(current);
      Labels labels;
      for (int t : times) labels.push_back(sleepLabel(t));
      choose("自动深睡",labels,indexOf(times,current),[times](int i) {
        settings().deepSleepMin=times[i];
        settingsSave();
      });
    },ink::Icon::Sleep);
    add("横放切到桌面",onOff(s.autoDesk),[] { toggle(settings().autoDesk); },ink::Icon::Display);
    add("清理残影","全屏刷新",[] { app::invalidate(Refresh::Clean); },ink::Icon::Clean);
    add("设备与维护",FW_VERSION,[] { app::push(new DeviceSettings()); },ink::Icon::Device);
  }
 private:
  size_t clockRow_=0;
  int minute_=-2;
};
View *newSystemSettings() { return new SystemSettings(); }
