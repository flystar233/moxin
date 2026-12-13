#pragma once
#include "gfx.h"

namespace ink {
int margin();
int top();
int footH();
int available();
int rowHeight(int count);
enum class Icon : uint8_t { None, Network, Transfer, Time, Sleep, Display, Clean, Device };
void heading(const String &title, const String &status, bool shelf=false);
void footer(const String &hint);
void row(int cy, int height, const String &label, const String &value, bool selected,
         Icon icon=Icon::None);
}  // namespace ink
