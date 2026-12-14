#pragma once
#include "app.h"

namespace app {

// 深睡时 RTC 内存里留着的东西：醒来按它重画睡前那一帧当作局刷基准
struct Resume {
  uint32_t magic;
  uint8_t root;      // 0 桌面 1 阅读
  uint8_t pose;
  uint8_t partials;
  bool regime;       // 处在"深睡状态"：定时醒来更新完就接着睡，直到有人操作
  uint8_t lowBat;
  bool frameInvalid;
  uint8_t fastFulls;
  Climate lastClimate;
  DateTime sampledAt;
  uint16_t sampleAge;  // 预计距最近一次有效采样的分钟数
  uint32_t deepWakes;
  SysState drawn;    // 最后一帧画的是哪个状态
};
static const uint32_t RESUME_MAGIC = 0x45494E4C;

// 仅在 app 内部共享。界面通过 sys() 只读访问当前状态。
extern Resume retained;
extern SysState current;
const BootInfo &bootInfo();
int clockStep();

namespace screen {
uint8_t rotation();
void setRoot(View *view);
void restoreRoot();
void finishLoop(bool waitClimate);
void renderForSleep();
bool pending();
uint32_t lastRefresh();
int partials();
}

namespace sensors {
void prepare(bool resumed);
void startPolling(bool resumed);
void requestClimate();
bool pending();
bool waitClimate();
void autoTime();
}

namespace power {
void recordWake();
bool shuttingDown();
void maybeSleep();
}

}  // namespace app
