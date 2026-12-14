#include "internal.h"

#include "core/settings.h"
#include "esp_sleep.h"
#include "input/events.h"
#include "input/keys.h"
#include "input/motion.h"
#include "reader/controller.h"
#include "reader/library.h"
#include "ui/gfx.h"
#include "ui/views.h"
#include "voice/tts.h"

void consolePoll();  // console.cpp

namespace app {

static uint8_t s_pose = POSE_DESK;       // 当前用来显示的姿态（不会是 UNKNOWN）
static BootInfo s_boot{};
RTC_DATA_ATTR Resume retained;

const BootInfo &bootInfo() { return s_boot; }
uint8_t pose() { return s_pose; }

bool fastDeskWake(WakeInfo wake) {
  return wake.reason == WAKE_TIMER &&
         retained.magic == RESUME_MAGIC && !retained.root && retained.regime;
}

// 物理键 → 逻辑键：倒着拿时上下两个键对调
static Key mapKey(uint8_t pk) {
  if (pk == PK_MENU) return Key::Menu;
  uint8_t r = screen::rotation();
  bool flip = r == ROT_READ_FLIP || r == ROT_DESK_FLIP;
  return ((pk == PK_UPPER) != flip) ? Key::Prev : Key::Next;
}

void enterReading() {
  if (!poseIsReading(s_pose)) s_pose = POSE_READ;
  if (!rootIsReader()) screen::setRoot(newReaderView());
  else popToRoot(Refresh::Full);
}

void enterDesk() {
  if (tts::active()) tts::stop();  // 切到桌面就不念了（省电）
  if (!poseIsDesk(s_pose)) s_pose = POSE_DESK;
  if (rootIsReader()) screen::setRoot(newDeskView());
  else popToRoot(Refresh::Full);
}

// ---------------------------------------------------------------------
// 姿态
// ---------------------------------------------------------------------
// 朗读中翻到横放先记下来，等不念了再按这个姿态处理（不然会一直卡在竖屏阅读界面）
static uint8_t s_pendingPose = POSE_UNKNOWN;

static void onPose(uint8_t p) {
  if (p == POSE_UNKNOWN) return;
  View *t = top();
  if (t && !t->acceptsPose()) return;
  uint8_t oldRot = screen::rotation();
  if (poseIsReading(p)) {
    s_pendingPose = POSE_UNKNOWN;
    s_pose = p;
    if (!rootIsReader()) { screen::setRoot(newReaderView()); return; }
  } else {
    // 朗读中翻转设备不切桌面、也不停朗读：想换个姿势接着听
    if (tts::active()) {
      s_pendingPose = p;
      return;
    }
    if (rootIsReader() && !settings().autoDesk) return;  // 躺着看书：设置里关了自动切桌面
    s_pose = p;
    if (rootIsReader()) { screen::setRoot(newDeskView()); return; }
  }
  if (screen::rotation() != oldRot) invalidate(Refresh::Full);
}

// ---------------------------------------------------------------------
// 事件
// ---------------------------------------------------------------------
static runtime::TapAction readerTapAction() {
  if (!readerVisible()) return runtime::TapAction::None;
  const auto &s = settings();
  return runtime::tapAction(tts::active(), s.tapTurn, s.ttsTapPause);
}

static void handle(const Event &e) {
  // 刷屏期间朗读可能已结束，丢弃排队的旧动作。
  if (e.type == EV_TAP2 && (!e.a || e.a != static_cast<uint8_t>(readerTapAction()))) return;
  markActivity();
  if (retained.regime && current.clockStep > 1) invalidate();
  current.clockStep = 0;
  retained.regime = false;
  View *t = top();
  if (!t) return;
  switch (e.type) {
    case EV_KEY_SHORT:
    case EV_KEY_LONG:
    case EV_KEY_REPEAT: {
      static const char *kn[] = {"菜单", "上一页", "下一页"};
      static const char *tn[] = {"短按", "长按", "连发"};
      Key k = mapKey(e.a);
      Serial.printf("[键] %s %s（%s）\n", tn[e.type], kn[(int)k], t->name());
      t->onKey(k, e.type == EV_KEY_SHORT ? Press::Short : e.type == EV_KEY_LONG ? Press::Long : Press::Repeat);
      break;
    }
    case EV_POWER_SHORT:
      Serial.println("[键] 电源键短按 → 全刷清残影");
      invalidate(Refresh::Clean);
      break;
    case EV_POWER_LONG: shutdown(); break;
    case EV_TAP2: Serial.println("[敲击] 双击"); t->onTap(static_cast<runtime::TapAction>(e.a)); break;
    case EV_POSE: onPose(e.a); break;
  }
}

// ---------------------------------------------------------------------
// 启动、主循环
// ---------------------------------------------------------------------
void applySettings(bool initialPose) {
  Settings &s = settings();
  if (s.calibrated) motionSetAxes(s.axTop, s.sgTop, s.axKey, s.sgKey, initialPose);
  motionSetTapThr(s.tapThr);
  gfx::d().setPartialFrames(s.pfBlack, s.pfWhite);
}

void begin(const BootInfo &b) {
  s_boot = b;
  settingsLoad();
  libraryBegin();
  bool resumed = b.wake.reason != WAKE_NONE && retained.magic == RESUME_MAGIC;
  if (!resumed) retained = Resume{};
  sensors::prepare(resumed);
  applySettings(true);
  refreshSensors(true);
  xQueueReset(g_events);  // 开机过程中攒下的事件不要了
  uint8_t p = POSE_UNKNOWN;
  if (b.hasAcc) p = motionPose();
  if (resumed) {
    power::recordWake();
    s_pose = retained.pose;
    screen::restoreRoot();
    Serial.printf("[睡] 从深睡醒来（第 %lu 次）：%s\n", (unsigned long)retained.deepWakes,
                  b.wake.reason == WAKE_TIMER ? "定时" : b.wake.reason == WAKE_KEY ? "按键" : b.wake.reason == WAKE_USB ? "插 USB" : "其他");
    if (b.wake.reason != WAKE_TIMER) retained.regime = false;
    if (p != POSE_UNKNOWN && p != s_pose) { retained.regime = false; onPose(p); }
    invalidate(Refresh::Partial);
    // 叫醒它的那个键当作按了一下（按键事件在醒来的过程中已经错过了）
    if (b.wake.reason == WAKE_KEY) {
      uint8_t pk = keyFromPin(b.wake.pin);
      if (pk <= PK_LOWER) postEvent(EV_KEY_SHORT, pk);
    }
  } else {
    if (p == POSE_UNKNOWN) p = POSE_DESK;  // 平放或读不到姿态：先进桌面
    s_pose = p;
    screen::setRoot(poseIsReading(s_pose) ? newReaderView() : newDeskView());
  }
  sensors::startPolling(resumed);
  markActivity();
}

// 开机没认到加速度计（总线被卡住等）：运行中每 10 秒再找一次，找到就把姿态和敲击检测接上
static void retryMotion() {
  static uint32_t last = 0;
  if (s_boot.hasAcc || (retained.regime && !usbPresent())) return;
  if (millis() - last < 10000 && !(s_boot.wake.reason == WAKE_TIMER && last == 0)) return;
  last = millis();
  if (!motionBegin()) return;
  s_boot.hasAcc = true;
  applySettings(true);
  uint8_t p = motionPose();
  if (p != POSE_UNKNOWN && p != s_pose) onPose(p);
  Serial.println("[姿态] 加速度计找到了，姿态和敲击检测已启用");
}

static void tickSpeech() {
  tts::tick();  // 按句取文、自动翻页、收尾（在渲染之前，翻页这一轮就画出来）
  String ttsMsg;
  switch (tts::pollEvent(ttsMsg)) {
    case tts::EV_ERROR: toast("朗读出错", ttsMsg, 4000); break;
    case tts::EV_DONE: toast("朗读结束", ttsMsg, 1500); break;
    default: break;
  }
  // 朗读时翻到横放被记下来了：等不念了再切桌面（不然设备是横的、界面还是竖的）
  if (!tts::active() && s_pendingPose != POSE_UNKNOWN) {
    uint8_t pp = s_pendingPose;
    s_pendingPose = POSE_UNKNOWN;
    onPose(pp);
  }
}

void loop() {
  if (retained.regime && usbPresent()) {
    retained.regime = false;
    current.clockStep = 0;
    invalidate();
  }
  consolePoll();
  retryMotion();
  motionSetTapAction(readerTapAction());
  sensors::autoTime();
  Event e;
  while (xQueueReceive(g_events, &e, 0) == pdTRUE) handle(e);
  reader::flushProgress(false);
  tickSpeech();
  if (View *t = top()) t->onTick();
  refreshSensors(false);
  screen::finishLoop(sensors::waitClimate());
  power::maybeSleep();
  delay(5);
}

}  // namespace app
