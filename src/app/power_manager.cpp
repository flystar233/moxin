#include "internal.h"

#include "board/sensors.h"
#include "board/storage.h"
#include "core/ota.h"
#include "core/settings.h"
#include "driver/gpio.h"
#include "esp_sleep.h"
#include "input/events.h"
#include "input/keys.h"
#include "input/motion.h"
#include "net/wifi.h"
#include "reader/controller.h"
#include "ui/gfx.h"
#include "ui/views.h"
#include "voice/tts.h"

namespace app {

static bool s_sleepForce = false, s_shuttingDown = false;
static uint32_t s_lastAct = 0, s_awakeUntil = 0;
static SleepStat s_st{};

void markActivity() { s_lastAct = millis(); }
const SleepStat &sleepStat() { return s_st; }
void setSleepForce(bool on) { s_sleepForce = on; }
bool sleepForce() { return s_sleepForce; }
void power::recordWake() { s_st.deepWakes = ++retained.deepWakes; }
bool power::shuttingDown() { return s_shuttingDown; }

int clockStep() {
  const Settings &st = settings();
  return runtime::interval(st.deskMode, st.nightStart, st.nightEnd, current.now.hour, current.timeOk);
}

// ---------------------------------------------------------------------
// 关机
// ---------------------------------------------------------------------
void shutdown(const char *reason) {
  s_shuttingDown = true;
  if (tts::active()) tts::stop();  // 先停下来，别念着关机
  Serial.printf("[电源] 关机%s%s\n", reason ? "：" : "", reason ? reason : "");
  if (rootIsReader()) reader::saveProgress();
  gfx::setRotation(screen::rotation());
  if (!reason) busy("正在关机…");  // 先马上给个反应，再全刷关机画面
  current.usb = usbPresent();
  gfx::clear();
  drawShutdownScreen(reason);
  gfx::show(true);
  retained.magic = 0;
  gaugeSleep();
  ampOff();
  sdPower(false);
  while (powerKeyDown()) delay(10);  // 按着键时 ON 被按键拉着，要等松手才断得掉
  delay(50);
  ota::confirm("关机");
  powerCut();
  // 还活着：R33 点了锡，或开发时一直供电
  Serial.println("[电源] 断不了电（R33 跳线或一直有电），待机：长按电源键 3 秒重新开机");
  for (;;) {
    uint32_t t0 = millis();
    while (powerKeyDown()) {
      if (millis() - t0 > PWR_LONG_MS) {
        powerHoldOn();
        ota::confirm("重启");
        ESP.restart();
      }
      delay(10);
    }
    delay(50);
  }
}

// ---------------------------------------------------------------------
// 省电
// ---------------------------------------------------------------------
static bool onBattery() { return !usbPresent() || s_sleepForce; }

static void wakePin(int pin, gpio_int_type_t level) {
  gpio_sleep_sel_dis((gpio_num_t)pin);  // 睡着时保持正常的输入配置（不被隔离），才能当唤醒源
  gpio_wakeup_enable((gpio_num_t)pin, level);
}

// 浅睡（light sleep）：内存、PSRAM、屏的帧缓存都保留，醒来几毫秒，翻页照样局刷
static void lightSleep() {
  bool usb = usbPresent();
  bool shock = readerVisible() && settings().tapTurn;
  if (bootInfo().hasAcc && !motionPause(true)) {
    motionPause(false);
    s_awakeUntil = millis() + TAP_WAIT_AFTER_SHOCK_MS;
    return;
  }
  // 采样任务在暂停前可能刚刚识别了敲击。先处理已识别的双击，或继续等第二下。
  if (uxQueueMessagesWaiting(g_events)) {
    motionPause(false);
    return;
  }
  bool shockArmed = false;
  if (shock) {
    uint32_t now = millis();
    uint32_t wait = bootInfo().hasAcc ? motionTapWaitMs(now) : 0;
    if (wait) {
      // 第一击还在配对窗口内，保持软件采样等第二下。
      motionPause(false);
      s_awakeUntil = now + wait;
      return;
    }
    shockArmed = bootInfo().hasAcc && motionShockArm();
    if (!shockArmed) {
      // 准备失败也不能一直清醒：退化为无敲击浅睡（按键 / 定时仍能唤醒），下次醒来重试。
      static uint32_t lastLog = 0;
      if (millis() - lastLog > 10000) {
        lastLog = millis();
        Serial.println("[睡] 敲击唤醒准备失败，本次按无敲击浅睡");
      }
    }
  }

  for (int p : {PIN_KEY_MENU, PIN_KEY_PREV, PIN_KEY_NEXT, PIN_PWR_KEY_N}) {
    if (keyStuck(p)) gpio_wakeup_disable((gpio_num_t)p);  // 卡住的键一直是低，当唤醒源会刚睡就醒
    else wakePin(p, GPIO_INTR_LOW_LEVEL);
  }
  if (!usb) wakePin(PIN_USB_PRES, GPIO_INTR_HIGH_LEVEL); else gpio_wakeup_disable((gpio_num_t)PIN_USB_PRES);
  if (shockArmed) wakePin(PIN_ACC_INT2, GPIO_INTR_HIGH_LEVEL); else gpio_wakeup_disable((gpio_num_t)PIN_ACC_INT2);
  esp_sleep_enable_gpio_wakeup();
  esp_sleep_enable_timer_wakeup((uint64_t)(readerVisible() ? SLEEP_TICK_READ_MS : SLEEP_TICK_MS) * 1000);

  Serial.flush();
  uint32_t t0 = millis();
  esp_light_sleep_start();
  uint32_t t1 = millis();
  esp_sleep_disable_wakeup_source(ESP_SLEEP_WAKEUP_TIMER);
  s_st.sleeps++;
  s_st.msAsleep += t1 - t0;

  esp_sleep_wakeup_cause_t why = esp_sleep_get_wakeup_cause();
  if (why == ESP_SLEEP_WAKEUP_TIMER) {
    s_st.byTimer++;
    s_awakeUntil = t1 + TICK_AWAKE_MS;           // 只醒一下：让姿态任务采几次样、主循环看看分钟
  } else if (why == ESP_SLEEP_WAKEUP_GPIO && shockArmed && motionSeedTap(t1)) {
    s_st.byShock++;
    s_awakeUntil = t1 + TAP_WAIT_AFTER_SHOCK_MS;
  } else if (usbPresent() && !usb) {
    s_st.byUsb++;
    markActivity();
  } else {
    s_st.byKey++;
    s_awakeUntil = t1 + 300;                      // 按键事件随后到，事件里会再续上空闲时间
  }
  motionPause(false);
}

static void enterDeepSleep(uint32_t wakeSec) {
  bool reader = rootIsReader();
  Serial.printf("[睡] 深睡（%s）%s\n", reader ? "阅读" : "桌面", wakeSec ? "，定时醒来更新" : "，按键叫醒");
  if (reader) {  // 页脚画上"休眠中"，让人知道按键要等一下
    reader::saveProgress();
    screen::renderForSleep();
  }
  if (!reader && wakeSec) {
    uint8_t step = clockStep();
    if (current.clockStep != step && (step > 1 || current.clockStep > 1)) {
      current.clockStep = step;
      screen::renderForSleep();
    }
    retained.sampleAge += (wakeSec + current.now.second) / 60;
    if (retained.sampleAge > 1440) retained.sampleAge = 1440;
  }
  retained.magic = RESUME_MAGIC;
  retained.root = reader ? 1 : 0;
  retained.pose = pose();
  retained.partials = screen::partials();
  retained.regime = true;
  if (bootInfo().hasAcc) motionLowPower();
  ampOff();
  gaugeSleep();  // 电量计深睡期间约 0.5µA（醒来 gaugeBegin() 会重新唤醒）
  ota::confirm("深睡");  // 没确认就深睡，醒来时 bootloader 会当成没跑稳而退回旧版
  powerDeepSleep(wakeSec * 1000, true, true);
}

void deepSleepNow(uint32_t wakeSec) {
  if (!tts::stop()) return;
  if (!rootIsReader() && wakeSec == 0) wakeSec = runtime::wakeSeconds(clockStep(), current.now.minute, current.now.second);
  popToRoot(Refresh::None);
  enterDeepSleep(wakeSec);
}

void power::maybeSleep() {
  uint32_t now = millis();
  View *t = top();
  if (!t || !onBattery()) return;
  if (current.bat.ok && !current.bat.mv && now < 2000) return;
  if (net::busy()) return;  // Wi-Fi 在用（配网、传输、后台对时）：睡了就断了
  if (screen::pending() || uxQueueMessagesWaiting(g_events) || !keysAllReleased() || sensors::pending()) return;

  // 朗读中不能睡：浅睡会停 Wi-Fi 和 CPU，正在播的声音会断断续续；深睡更不用说
  if (tts::active()) return;

  // 定时醒来更新完就继续深睡；正常运行时从最后一次操作开始算，不把刷屏算进去。
  uint32_t deepMs = (uint32_t)settings().deepSleepMin * 60000UL;
  bool deep = retained.regime || (deepMs && now - s_lastAct >= deepMs);
  if (deep && (int32_t)(now - s_awakeUntil) >= 0) {
    if (!t->isRoot()) { popToRoot(Refresh::Full); return; }  // 菜单开着就先关掉，画完下一轮再睡
    uint32_t wake = rootIsReader() ? 0 : runtime::wakeSeconds(clockStep(), current.now.minute, current.now.second);
    enterDeepSleep(wake);
  }

  if (!settings().lightSleep) return;
  uint32_t idle = t->idleMs();
  if (now - s_lastAct < idle || now - screen::lastRefresh() < idle || (int32_t)(now - s_awakeUntil) < 0) return;
  lightSleep();
}

}  // namespace app
