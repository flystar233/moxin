#include "internal.h"

#include <memory>
#include <vector>

#include "input/events.h"
#include "reader/controller.h"
#include "ui/book_transfer.h"
#include "ui/gfx.h"
#include "ui/views.h"

namespace app {

static std::vector<std::unique_ptr<View>> s_stack;
static std::vector<std::unique_ptr<View>> s_retired;
static Refresh s_dirty = Refresh::None;
static int s_partials = 0;               // 上次全刷以后局刷了几次
static bool s_sleepBadge = false;
static uint32_t s_lastRefresh = 0;

bool rootIsReader() { return !s_stack.empty() && s_stack.front()->rootKind() == View::Root::Reader; }
bool readerVisible() { return s_stack.size() == 1 && rootIsReader(); }
bool sleepBadge() { return s_sleepBadge; }
bool screen::pending() { return s_dirty != Refresh::None; }
uint32_t screen::lastRefresh() { return s_lastRefresh; }
int screen::partials() { return s_partials; }

uint8_t screen::rotation() {
  if (rootIsReader()) return pose() == POSE_READ_FLIP ? ROT_READ_FLIP : ROT_READ;
  return pose() == POSE_DESK_FLIP ? ROT_DESK_FLIP : ROT_DESK;
}

View *top() { return s_stack.empty() ? nullptr : s_stack.back().get(); }

// 界面可能在自己的 onKey 回调里出栈，统一延迟到本轮主循环末尾析构。
static void retireAbove(size_t keep) {
  while (s_stack.size() > keep) {
    s_retired.push_back(std::move(s_stack.back()));
    s_stack.pop_back();
  }
}

void invalidate(Refresh r) {
  if (r > s_dirty) s_dirty = r;  // None < Partial < Full < Clean
}

void push(View *v) {
  s_stack.emplace_back(v);
  v->onShow();
  invalidate(Refresh::Partial);
}

void pop(Refresh r) {
  if (s_stack.size() <= 1) return;
  retireAbove(s_stack.size() - 1);
  View *t = top();
  t->onShow();
  invalidate(r != Refresh::None ? r : t->isRoot() ? Refresh::Full : Refresh::Partial);
}

void popToRoot(Refresh r) {
  retireAbove(1);
  if (top()) top()->onShow();
  invalidate(r);
}

void screen::setRoot(View *v) {
  if (rootIsReader()) reader::flushProgress();
  retireAbove(0);
  s_stack.emplace_back(v);
  gfx::setRotation(rotation());
  v->onShow();
  invalidate(Refresh::Full);  // 切模式全刷（文档）
  if (!rootIsReader()) sensors::requestClimate();
  Serial.printf("[界面] %s，%s\n", v->name(), poseName(pose()));
}

void screen::restoreRoot() {
  s_partials = retained.partials;
  View *root = retained.root ? newReaderView() : newDeskView();
  s_stack.emplace_back(root);
  // 重画睡前那一帧，当作局刷的基准（屏上现在就是它）
  SysState real = current;
  current = retained.drawn;
  s_sleepBadge = retained.root == 1;
  gfx::setRotation(rotation());
  gfx::clear();
  root->draw();
  if (!retained.frameInvalid) gfx::d().assumeShown();
  current = real;
  s_sleepBadge = false;
  root->onShow();
}

void drawBelow(const View *self) {
  for (size_t i = 1; i < s_stack.size(); i++)
    if (s_stack[i].get() == self) { s_stack[i - 1]->draw(); return; }
}

static void render() {
  View *t = top();
  if (!t) return;
  gfx::setRotation(screen::rotation());
  bool clean = s_dirty == Refresh::Clean || retained.frameInvalid;
  bool full = clean || s_dirty == Refresh::Full || s_partials >= t->fullEvery();
  // 快速全刷（假装高温的短波形）冷天驱动不到位、残影也清得不彻底：
  // 室温低于 FAST_FULL_MIN_C 时不用；每 FAST_FULL_MAX 次快刷换一次标准全刷
  uint8_t &fastFulls = retained.fastFulls;
  if (full && !clean) {
    bool cold = current.clim.ok && current.clim.temp < FAST_FULL_MIN_C;
    if (cold || ++fastFulls >= FAST_FULL_MAX) clean = true;
  }
  if (clean) fastFulls = 0;
  s_dirty = Refresh::None;
  gfx::clear();
  t->draw();
  bookTransfer::drawResult();
  bool ok = clean ? gfx::showClean() : gfx::show(full);
  retained.frameInvalid = !ok;
  if (!ok) return;
  if (full) s_partials = 0;
  else s_partials++;
  retained.drawn = current;
  s_lastRefresh = millis();  // 时钟和传感器也会刷屏，只延后浅睡。
}

void screen::renderForSleep() {
  s_sleepBadge = rootIsReader();
  s_dirty = Refresh::Partial;
  render();
}

void screen::finishLoop(bool waitClimate) {
  if (pending() && !waitClimate) render();
  bookTransfer::tick();
  s_retired.clear();
}

void toast(const String &a, const String &b, uint32_t ms) { push(newMessageView(a, b, ms)); }

void busy(const char *msg) {
  gfx::setRotation(screen::rotation());
  drawBusyBox(msg);
  bool clean = retained.frameInvalid;
  retained.frameInvalid = !(clean ? gfx::showClean() : gfx::show(false));
  if (!retained.frameInvalid) s_partials = clean ? 0 : s_partials + 1;
}

// USB 和 WebServer 都在主循环中同步收文件。绘制仍在主线程，屏幕走 SPI，
// 数据走 USB / Wi-Fi 和 SD_MMC。下一次修改画布或回到主循环前必定等待局刷结束。
static SemaphoreHandle_t s_frameDone = nullptr;
static bool s_framePending = false, s_frameOk = false;

void finishUploadFrame() {
  if (!s_framePending) return;
  xSemaphoreTake(s_frameDone, portMAX_DELAY);
  s_framePending = false;
  retained.frameInvalid = !s_frameOk;
  if (s_frameOk) ++s_partials;
}

void uploadFrame(void (*draw)()) {
  finishUploadFrame();
  if (retained.frameInvalid) return;
  if (!s_frameDone) s_frameDone = xSemaphoreCreateBinary();
  gfx::setRotation(screen::rotation());
  draw();
  // 不调用 gfx::show，避免在 USB 二进制数据和回执之间插入刷屏日志。
  if (s_frameDone && xTaskCreate([](void *) {
        s_frameOk = panel().refreshPartial();
        xSemaphoreGive(s_frameDone);
        vTaskDelete(nullptr);
      }, "bookScreen", 4096, nullptr, 1, nullptr) == pdPASS) {
    s_framePending = true;
  } else {
    retained.frameInvalid = !panel().refreshPartial();
    if (!retained.frameInvalid) ++s_partials;
  }
}

}  // namespace app
