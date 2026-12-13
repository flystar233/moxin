#pragma once
#include <stdint.h>

struct Glyph {
  uint8_t w, h;         // 点阵宽高
  int8_t xo, yo;        // xo：左边离笔位；yo：顶边在基线以上多少像素
  uint8_t adv;          // 前进宽度
  const uint8_t *bits;  // 每行按字节补齐，高位在左，1 = 黑
};
