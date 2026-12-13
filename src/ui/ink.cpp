#include "ink.h"
#include "menu_logic.h"
#include "text/utf8.h"

namespace ink {
static int P(int v) { return v<0 ? -gfx::px(-v) : gfx::px(v); }
static bool wide() { return gfx::W() > gfx::H(); }
static int margin() { return P(wide() ? 26 : 17); }
int top() { return P(wide() ? 44 : 56); }
int available() { return gfx::H()-top()-P(11); }
int rowHeight(int count) {
  return menu::rowHeight(available(),count,P(34)+1);
}
static int baseline(int cy, Font f) {
  return cy+gfx::ascent(f)-gfx::lineH(f)/2;
}
void heading(const String &title, const String &status, bool shelf) {
  int x=margin(), right=gfx::W()-x, cy=top()/2;
  int end=right-gfx::textW(status,Font::Small)-P(9);
  int y=baseline(cy,Font::Ui);
  // 按预览使用界面字，标题字间略加留白。
  int gap=P(1);
  if (gfx::textW(title)+int(title.length())*gap>end-x) gap=0;
  String name=gfx::fit(title,Font::Ui,end-x-1);
  for (uint32_t i=0;i<name.length();) {
    char glyph[5]={};
    utf8Encode(utf8Next(name.c_str(),name.length(),i),glyph);
    gfx::text(x+1,y,glyph);
    x+=gfx::text(x,y,glyph)+gap;
  }
  gfx::textRight(right,baseline(cy,Font::Small),status,Font::Small);
  if (!shelf) gfx::d().fillRect(margin(),top()-P(2),right-margin(),P(1),EPD_BLACK);
}

// 只有系统设置首页配图，二级菜单留给名称和当前值。
static void sectionIcon(int cx, int cy, Icon icon) {
  auto &d=gfx::d();
  auto line=[&](int a,int b,int c,int e) {
    for (int i=0;i<max(1,P(1));++i) {
      int dx=abs(a-c)<abs(b-e) ? i : 0, dy=i-dx;
      d.drawLine(cx+P(a)+dx,cy+P(b)+dy,cx+P(c)+dx,cy+P(e)+dy,EPD_BLACK);
    }
  };
  switch (icon) {
    case Icon::Transfer:
      line(-8,-4,7,-4);
      line(3,-8,7,-4);
      line(3,0,7,-4);
      line(-7,4,8,4);
      line(-7,4,-3,0);
      line(-7,4,-3,8);
      break;
    case Icon::Sleep:
      d.fillCircle(cx,cy,P(8),EPD_BLACK);
      d.fillCircle(cx+P(3),cy-P(3),P(7),EPD_WHITE);
      break;
    case Icon::Clean:
      for (int s : {-1,1}) for (int t : {-1,1}) {
        line(-2,8*s,-2+2*t,2*s);
        line(-2+2*t,2*s,-2+7*t,0);
      }
      line(5,-7,5,-3);
      line(3,-5,7,-5);
      break;
    case Icon::Display:
      for (int i=0;i<P(1);++i)
        d.drawRoundRect(cx-P(8)+i,cy-P(7)+i,2*P(8)+1-2*i,P(11)-2*i,P(2),EPD_BLACK);
      line(0,4,0,7);
      line(-4,7,4,7);
      break;
    case Icon::Time:
      for (int i=0;i<P(1);++i) d.drawCircle(cx,cy,P(8)-i,EPD_BLACK);
      line(0,-4,0,0);
      line(0,0,4,2);
      break;
    case Icon::Network:
      for (int r : {5,9,13}) {
        for (int s : {-1,1}) {
          line(0,7-r,s*r/3,7-r+1);
          line(s*r/3,7-r+1,s*r*2/3,7-r+r/3);
        }
      }
      d.fillCircle(cx,cy+P(7),P(1),EPD_BLACK);
      break;
    case Icon::Device:
      for (int y : {-6,0,6}) {
        int x=cx+P(y ? -3 : 3);
        line(-8,y,8,y);
        d.fillCircle(x,cy+P(y),P(2),EPD_BLACK);
        d.fillCircle(x,cy+P(y),P(2)-P(1),EPD_WHITE);
      }
      break;
    default: break;
  }
}
void row(int cy,int height,const String &label,const String &value,bool selected,Icon icon) {
  int m=margin(),right=gfx::W()-m, x=m+P(14);
  if (icon!=Icon::None) {
    sectionIcon(m+P(19),cy,icon);
    x=m+P(41);
  }
  int space=right-P(12)-x;
  int reserve=min(gfx::textW(label),space*55/100);
  String shown=gfx::fit(value,Font::Small,space-reserve-P(9));
  if (shown.length()) {
    gfx::textRight(right-P(12),baseline(cy,Font::Small),shown,Font::Small);
    space-=gfx::textW(shown,Font::Small)+P(9);
  }
  String name=gfx::fit(label,Font::Ui,space-1);
  gfx::text(x,baseline(cy,Font::Ui),name);
  if (selected) {
    gfx::text(x+1,baseline(cy,Font::Ui),name);
    for (int pos : {m,right-P(3)}) gfx::d().fillRect(pos,cy-P(8),P(3),P(16),EPD_BLACK);
  }
  gfx::hline(m,cy+height/2,right-m);
}
}  // namespace ink
