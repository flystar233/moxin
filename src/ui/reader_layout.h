#pragma once
#include "core/settings.h"
#include "gfx.h"

namespace ui {

// 分页与绘制共用同一套竖屏尺寸。
struct ReaderGeometry {
  int W, H;
  int mx;        // 左右边距
  int headH;     // 页眉高（含分隔线）
  int top;       // 正文第一行顶
  int lh;        // 行高
  int lines;     // 每页行数
};

inline ReaderGeometry readerGeometry() {
  ReaderGeometry g;
  int a = gfx::W(), b = gfx::H();
  g.W = min(a, b);  // 阅读总是竖屏；不依赖当前旋转，切界面时就能先分好页
  g.H = max(a, b);
  static const int MARGIN[] = {6, 12, 20};
  g.mx = MARGIN[settings().margin % 3] * g.W / 300;
  g.headH = gfx::lineH(Font::Small) + gfx::px(9);
  int footH = gfx::lineH(Font::Small) + gfx::px(8);
  g.top = g.headH + gfx::px(8);
  int size = gfx::bodySize();
  g.lh = (size * lineSpacingX10(settings().lineSpacing) + 5) / 10;
  int bottom = g.H - footH - gfx::px(6);
  // 最后一行连同下伸部分（约字号的 1/4）都要在 bottom 以内，离页脚留出空
  g.lines = max(1, (bottom - g.top - size - size / 4) / g.lh + 1);
  if (g.lines > 64) g.lines = 64;
  return g;
}

}  // namespace ui
