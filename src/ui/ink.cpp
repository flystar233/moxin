#include "ink.h"
#include "menu_logic.h"
#include "text/utf8.h"

namespace ink {
static int P(int v) { return v<0 ? -gfx::px(-v) : gfx::px(v); }
static bool wide() { return gfx::W() > gfx::H(); }
int margin() { return P(wide() ? 22 : 16); }
int top() { return P(wide() ? 42 : 50); }
int footH() { return gfx::lineH(Font::Small) + P(12); }
int available() { return gfx::H()-top()-footH()-P(4); }
int rowHeight(int count) {
  return menu::rowHeight(available(),count,P(wide() ? 34 : 40)+1);
}
static int baseline(int cy, Font f) {
  return cy+gfx::ascent(f)-gfx::lineH(f)/2;
}
void heading(const String &title, const String &status, bool shelf) {
  int x=margin(), right=gfx::W()-x, cy=(top()-P(4))/2;
  int sw=status.length() ? gfx::textW(status,Font::Small)+P(14) : 0;
  int end=right-sw-P(8);
  int y=baseline(cy,Font::Ui);
  gfx::d().fillRoundRect(x,y-gfx::ascent(Font::Ui)+P(2),max(2,P(2)),gfx::ascent(Font::Ui)-P(1),1,EPD_BLACK);
  x+=P(7);
  int gap=P(1);
  if (gfx::textW(title)+int(title.length())*gap>end-x) gap=0;
  String name=gfx::fit(title,Font::Ui,end-x-1);
  for (uint32_t i=0;i<name.length();) {
    char glyph[5]={};
    utf8Encode(utf8Next(name.c_str(),name.length(),i),glyph);
    x+=gfx::textBold(x,y,glyph)+gap-1;
  }
  if (status.length()) {
    int pw=gfx::textW(status,Font::Small)+P(8);
    gfx::badge(right-pw,baseline(cy,Font::Small),status,Font::Small,false);
  }
  if (!shelf) {
    gfx::d().fillRect(margin(),top()-P(4),right-margin(),max(2,P(1)),EPD_BLACK);
    gfx::dottedHLine(margin(),top()-1,right-margin(),max(2,P(2)));
  }
}

void footer(const String &hint) {
  int m=margin(), right=gfx::W()-m, fy=gfx::H()-footH();
  gfx::dottedHLine(m,fy,right-m,max(2,P(2)));
  if (hint.length()) {
    int fBase=gfx::H()-footH()/2+gfx::ascent(Font::Small)-gfx::lineH(Font::Small)/2;
    gfx::textCenter(gfx::W()/2,fBase,gfx::fit(hint,Font::Small,right-m),Font::Small);
  }
}

// 只有系统设置首页配图，二级菜单留给名称和当前值。
static void sectionIcon(int cx, int cy, Icon icon) {
  auto &d=gfx::d();
  int t=max(1,P(1));
  auto line=[&](int a,int b,int c,int e) {
    for (int i=0;i<t;++i) {
      int dx=abs(a-c)<abs(b-e) ? i : 0, dy=i-dx;
      d.drawLine(cx+P(a)+dx,cy+P(b)+dy,cx+P(c)+dx,cy+P(e)+dy,EPD_BLACK);
    }
  };
  switch (icon) {
    case Icon::Transfer:
      line(-7,-4,7,-4);
      line(3,-8,7,-4);
      line(3,0,7,-4);
      line(-7,4,7,4);
      line(-7,4,-3,0);
      line(-7,4,-3,8);
      break;
    case Icon::Sleep:
      d.fillCircle(cx-P(1),cy,P(7),EPD_BLACK);
      d.fillCircle(cx+P(3),cy-P(3),P(6),EPD_WHITE);
      line(5,-7,5,-3);
      line(3,-5,7,-5);
      break;
    case Icon::Clean: {
      // 闪耀星芒（清理残影）
      auto star=[&](int sx,int sy,int r) {
        d.drawLine(cx+P(sx),cy+P(sy)-P(r),cx+P(sx),cy+P(sy)+P(r),EPD_BLACK);
        d.drawLine(cx+P(sx)-P(r),cy+P(sy),cx+P(sx)+P(r),cy+P(sy),EPD_BLACK);
        if (r>=4) {
          d.drawLine(cx+P(sx)-1,cy+P(sy)-P(r)/2,cx+P(sx)-1,cy+P(sy)+P(r)/2,EPD_BLACK);
          d.drawLine(cx+P(sx)+1,cy+P(sy)-P(r)/2,cx+P(sx)+1,cy+P(sy)+P(r)/2,EPD_BLACK);
          d.drawLine(cx+P(sx)-P(r)/2,cy+P(sy)-1,cx+P(sx)+P(r)/2,cy+P(sy)-1,EPD_BLACK);
          d.drawLine(cx+P(sx)-P(r)/2,cy+P(sy)+1,cx+P(sx)+P(r)/2,cy+P(sy)+1,EPD_BLACK);
        }
      };
      star(-2,1,7);
      star(6,-5,3);
      break;
    }
    case Icon::Display:
      gfx::drawRoundFrame(cx-P(8),cy-P(7),2*P(8)+1,P(11),max(2,P(2)),t);
      line(0,4,0,7);
      line(-4,7,4,7);
      break;
    case Icon::Time:
      gfx::drawRoundFrame(cx-P(8),cy-P(8),P(16),P(16),P(8),t);
      d.fillCircle(cx,cy,max(1,P(1)),EPD_BLACK);
      line(0,-4,0,0);
      line(0,0,4,2);
      break;
    case Icon::Network: {
      // 真实圆弧采样画 Wi-Fi 信号波纹
      int oy=cy+P(6);
      for (int rr : {P(5),P(9),P(13)}) {
        for (int dy=0;dy<=rr;++dy) {
          for (int dx=-rr;dx<=rr;++dx) {
            if (abs(dx)>dy+1) continue;
            int d2=dx*dx+dy*dy;
            if (d2>=(rr-t)*(rr-t) && d2<=rr*rr) d.drawPixel(cx+dx,oy-dy,EPD_BLACK);
          }
        }
      }
      d.fillCircle(cx,oy,max(2,P(1)),EPD_BLACK);
      break;
    }
    case Icon::Device:
      for (int y : {-5,0,5}) {
        int x=cx+P(y ? -3 : 3);
        line(-7,y,7,y);
        d.fillCircle(x,cy+P(y),max(2,P(2)),EPD_BLACK);
        d.fillCircle(x,cy+P(y),max(1,P(1)),EPD_WHITE);
      }
      break;
    default: break;
  }
}

void row(int cy,int height,const String &label,const String &value,bool selected,Icon icon) {
  int m=margin(),right=gfx::W()-m, x=m+P(14);
  if (selected) {
    int ch=height-P(4), cy0=cy-ch/2, rad=max(3,P(4));
    gfx::shadowCard(m,cy0,right-m,ch,rad,max(1,P(2)),max(1,P(1)));
    gfx::d().fillRoundRect(m+P(3),cy0+P(4),max(3,P(3)),ch-P(8),max(1,P(1)),EPD_BLACK);
  }
  if (icon!=Icon::None) {
    sectionIcon(m+P(20),cy,icon);
    x=m+P(42);
  }
  int rightPad=right-P(10);
  int space=rightPad-x;
  int reserve=min(gfx::textW(label),space*55/100);
  int valW=0;
  bool isToggle=(value=="开" || value=="关");
  bool isTag=value.startsWith("当前") || value.startsWith("在读");
  if (isToggle) {
    valW=P(26)+P(8);
    gfx::toggleSwitch(rightPad,cy,value=="开");
  } else if (isTag) {
    String tag=value.startsWith("当前") ? String("当前") : String("在读");
    String rest=value.substring(tag.length());
    rest.trim();
    int tagW=gfx::textW(tag,Font::Small)+P(8);
    int restRoom=space-reserve-tagW-P(12);
    String shown=rest.length() && restRoom>P(12) ? gfx::fit(rest,Font::Small,restRoom) : String();
    int sBase=baseline(cy,Font::Small);
    if (shown.length()) {
      gfx::textRight(rightPad,sBase,shown,Font::Small);
      int rw=gfx::textW(shown,Font::Small);
      gfx::badge(rightPad-rw-P(6)-tagW,sBase,tag,Font::Small,true);
      valW=rw+P(6)+tagW+P(10);
    } else {
      gfx::badge(rightPad-tagW,sBase,tag,Font::Small,true);
      valW=tagW+P(10);
    }
  } else {
    String shown=gfx::fit(value,Font::Small,space-reserve-P(9));
    if (shown.length()) {
      gfx::textRight(rightPad,baseline(cy,Font::Small),shown,Font::Small);
      valW=gfx::textW(shown,Font::Small)+P(9);
    }
  }
  space-=valW;
  String name=gfx::fit(label,Font::Ui,max(P(20),space-1));
  int y=baseline(cy,Font::Ui);
  if (selected) gfx::textBold(x,y,name);
  else gfx::text(x,y,name);
  if (!selected) gfx::dottedHLine(m+P(4),cy+height/2,right-m-P(4),max(2,P(3)));
}
}  // namespace ink
