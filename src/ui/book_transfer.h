#pragma once

#include <Arduino.h>

namespace bookTransfer {
// 仅供主循环中的同步上传处理器使用。每次 begin 都要在返回主循环前 finish。
void begin(const String &path, uint32_t total, bool wireless);
void progress(uint32_t received);
void finish(bool saved, const String &error = "");
void drawResult();
void tick();
uint32_t revision();
}  // namespace bookTransfer
