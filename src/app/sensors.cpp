#include "internal.h"

#include "core/settings.h"
#include "net/wifi.h"

namespace app {

SysState current{};
static uint32_t s_gaugeAt = 0, s_co2At = 0, s_rtcAt = 0;
static bool s_co2Pending = false;
static bool s_co2Now = false;            // 下一轮就测一次 CO2（不等 CO2_POLL_MS）
static bool s_deferredCo2 = false;
static bool s_waitClimate = false;

const SysState &sys() { return current; }
void sensors::requestClimate() { s_co2Now = true; }
bool sensors::pending() { return s_co2Pending; }

bool sensors::waitClimate() {
  if (!s_co2Pending || !retained.regime) s_waitClimate = false;
  return s_waitClimate;
}

void sensors::prepare(bool resumed) {
  s_deferredCo2 = fastDeskWake(bootInfo().wake);
  if (resumed) {
    current.clim = retained.lastClimate;
    current.co2Present = retained.drawn.co2Present;
  }
}

void sensors::startPolling(bool resumed) {
  if (resumed) {
    if (current.clim.ok)
      Serial.printf("[环境] 恢复 %02u:%02u 采样 %d ppm\n", retained.sampledAt.hour, retained.sampledAt.minute, current.clim.co2);
    s_co2At = millis();
    if (!retained.regime) s_co2Now = true;
    else if (!retained.root) {
      current.clockStep = current.usb ? 1 : clockStep();
      s_co2Now = !current.clim.ok || runtime::sampleDue(clockStep(), retained.sampleAge);
      s_waitClimate = s_co2Now;
      if (current.usb) retained.regime = false;
    }
  }
  if (!s_co2At) s_co2At = millis();
}

void refreshSensors(bool force) {
  uint32_t now = millis();
  current.usb = usbPresent();
  if (bootInfo().hasRtc && (force || now - s_rtcAt >= 1000)) {
    s_rtcAt = now;
    rtcRead(current.now);
    current.timeOk = rtcTimeTrusted();
  }
  // 电量计刚唤醒时 VCELL 还是 0，2 秒后补读一次
  bool gaugeStale = current.bat.ok && current.bat.mv == 0 && now - s_gaugeAt >= 2000;
  if (bootInfo().hasGauge && (force || gaugeStale || now - s_gaugeAt >= GAUGE_POLL_MS)) {
    s_gaugeAt = now;
    gaugeRead(current.bat);
    // 低电量：用电池、连续两次读数都低才关机（一次可能是翻页时的压降）
    bool low = !current.usb && current.bat.ok && current.bat.mv > 2500 && current.bat.mv < BAT_CUTOFF_MV;
    if (!power::shuttingDown() && runtime::cutoff(retained.lowBat, low)) shutdown("电量低，请充电");
  }
  if (!s_deferredCo2) current.co2Present = co2Present();
  // CO2 只在桌面模式测（拿在手里会被呼气和体温影响）
  if ((s_deferredCo2 || current.co2Present) && !rootIsReader() && !s_co2Pending &&
      (s_co2Now || now - s_co2At >= CO2_POLL_MS)) {
    s_co2At = now;
    s_co2Now = false;
    s_co2Pending = co2Start();
    s_deferredCo2 = false;
    current.co2Present = co2Present();
  }
  Climate c;
  if (co2Poll(c)) {
    s_co2Pending = false;
    bool changed = !current.clim.ok || c.co2 != current.clim.co2 || (int)(c.temp * 10) != (int)(current.clim.temp * 10) ||
                   (int)c.rh != (int)current.clim.rh;
    current.clim = retained.lastClimate = c;
    retained.sampledAt = current.now;
    retained.sampleAge = 0;
    Serial.printf("[环境] CO2 %d ppm  %.1f°C  %.0f%%\n", c.co2, c.temp, c.rh);
    if (changed && !rootIsReader()) invalidate(Refresh::Partial);
  } else if (s_co2Pending && now - s_co2At > 3000) {
    s_co2Pending = false;  // 没读回来，算了
  }
}

// 每天自动联网对时（后台任务）：Wi-Fi 开着、有账号、电量够（插着电或电池 ≥ 3.5V，文档：低于它停止联网）、
// 没在看菜单时才做
void sensors::autoTime() {
  const Settings &st = settings();
  bool power = current.usb || (current.bat.ok && current.bat.mv >= 3500);
  View *t = top();
  bool allowed = bootInfo().hasRtc && st.wifiOn && st.autoTime && net::hasCredentials() && power && t && t->isRoot();
  net::autoSyncTick(current.now, current.timeOk, allowed);
  bool ok;
  if (net::autoSyncResult(ok)) {
    Serial.printf("[网] 自动对时%s\n", ok ? "成功" : "失败（这个小时内不再试）");
    if (ok) {
      refreshSensors(true);
      if (!rootIsReader()) invalidate(Refresh::Partial);
    }
  }
}

}  // namespace app
