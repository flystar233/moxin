#pragma once
#include <initializer_list>
#include <vector>
#include <string.h>

namespace menu {
inline int move(int cursor, int dir, int count, int rows, bool fast) {
  if (count < 2) return 0;
  if (!fast) return (cursor + count + dir) % count;
  int target = cursor + dir * rows;
  return target < 0 ? 0 : target < count ? target : count - 1;
}
// 只识别书名末尾的数字卷号、章节区间和“第 N 卷”。全数字书名不截断。
inline bool decimal(char c) { return c>='0' && c<='9'; }
inline int seriesLength(const char *s) {
  const int n = strlen(s);
  int i=n;
  for (const char *unit : {"卷","部","册","章","集"}) {
    if (i>=3 && !memcmp(s+i-3,unit,3)) { i-=3; break; }
  }
  int end=i;
  while (i && decimal(s[i-1])) --i;
  if (end==i) return n;
  if (i>1 && s[i-1]=='-' && decimal(s[i-2])) {
    --i;
    while (i && decimal(s[i-1])) --i;
  }
  if (i>=3 && !memcmp(s+i-3,"第",3)) i-=3;
  while (i && (s[i-1]==' ' || s[i-1]=='_' || s[i-1]=='-')) --i;
  return i ? i : n;
}

// 只将纯数字尾缀当作候选卷号。显示时还要核对相邻书名，避免改写单本书名。
inline int numericVolume(const char *title) {
  int len=seriesLength(title);
  const char *p=title+len;
  while (*p=='_' || *p==' ' || *p=='-') ++p;
  if (!decimal(*p)) return 0;
  while (decimal(*p)) ++p;
  return *p ? 0 : len;
}

// 逐段比较数值，避免大卷号转整数溢出。
inline bool volumeLess(const char *a, const char *b) {
  while (*a && *b) {
    if (decimal(*a) && decimal(*b)) {
      while (*a=='0') ++a;
      while (*b=='0') ++b;
      const char *x=a, *y=b;
      while (decimal(*a)) ++a;
      while (decimal(*b)) ++b;
      if (a-x!=b-y) return a-x<b-y;
      int diff=memcmp(x,y,a-x);
      if (diff) return diff<0;
    } else if (*a!=*b) return (unsigned char)*a < (unsigned char)*b;
    else { ++a; ++b; }
  }
  return !*a && *b;
}

inline bool joinHeading(const char *a,int pageA,const char *b,int pageB) {
  return *a && pageA>=0 && pageB>=pageA && pageB-pageA<=1 && strcmp(a,b)==0;
}
// 08 的原稿为 800×480 / 480×800。书脊位置按格子计算，选中反白不改变高度。
struct Spine { int x,y,w,h; };
inline Spine spine(int width, int height, int slot, int lift) {
  bool wide=width>height;
  int cols=wide ? 8 : 4, designW=wide ? 800 : 480, designH=wide ? 480 : 800;
  int margin=wide ? 42 : 28, step=wide ? 380 : 329;
  int cell=slot%cols;
  int cx=margin+((designW-2*margin)*(cell*2+1)+cols)/(2*cols);
  int w=wide ? 71 : 78;
  int base=(wide ? 70 : 89)+(slot/cols+1)*step-49;
  int top=(base-step+90-lift)*height/designH;
  return {(cx-w/2)*width/designW,top,w*width/designW,base*height/designH-top};
}

// 返回书名与尾注的 UTF-8 字节分界。只拆末尾的完整括注或卷号。
inline int spinePrefix(const char *s) {
  int n=strlen(s);
  for (const char *open : {"（","("}) {
    const char *close=*open=='(' ? ")" : "）";
    int size=strlen(close);
    if (n<=size || strcmp(s+n-size,close)) continue;
    const char *last=nullptr;
    for (const char *p=strstr(s,open);p;p=strstr(p+size,open)) last=p;
    if (last && last>s && last+2*size<s+n) return last-s;
  }
  return seriesLength(s);
}
inline int rowHeight(int height, int count, int limit) {
  int h = height / (count > 0 ? count : 1);
  return h < limit ? h : limit;
}
inline bool commit(int oldValue, int selected, bool cancel) {
  return !cancel && selected >= 0 && selected != oldValue;
}
inline bool confirm(bool yes, bool cancel) { return yes && !cancel; }
// 自定义分钟数插入常用档位；0 表示关闭自动深睡。
inline std::vector<int> sleepTimes(int current) {
  std::vector<int> steps;
  for (int minutes : {2,5,10,30,60}) {
    if (current>0 && current<minutes) steps.push_back(current);
    if (current<=minutes) current=0;
    steps.push_back(minutes);
  }
  if (current>0) steps.push_back(current);
  steps.push_back(0);
  return steps;
}
inline int hour(int cur, int delta, int other) {
  int next = (cur + delta + 24) % 24;
  return next == other ? (next + (delta > 0 ? 1 : 23)) % 24 : next;
}
// 最后一页不足一屏时带上前面的选项，便于比较相邻档位。
inline int firstRow(int cursor, int count, int visible) {
  if (count <= visible) return 0;
  int first = cursor / visible * visible;
  return first + visible > count ? count - visible : first;
}
inline int rows(int height, int line, int small, bool wide) {
  int count = height / (line + (wide ? small * 3 / 4 : small));
  int cap = wide ? 8 : 10;
  return count < 1 ? 1 : count > cap ? cap : count;
}
}  // namespace menu
