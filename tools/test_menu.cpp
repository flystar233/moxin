#include <algorithm>
#include <cassert>
#include <cstdio>
#include <initializer_list>
#include "ui/menu_logic.h"
#include "ui/toc_index.h"
#include "ui/transfer_progress.h"
using namespace menu;
int main() {
  assert(transfer::percent(0,0) == -1 && transfer::percent(101,100) == -1);
  assert(transfer::percent(0,100) == 0 && transfer::percent(1,4) == 25);
  assert(transfer::percent(3000000000u,4000000000u) == 75);
  assert(transfer::percent(100,100) == 99);
  transfer::Cadence progress{0,0};
  assert(!progress.due(499,50,100) && !progress.due(600,100,100));
  assert(progress.due(600,50,100) && !progress.due(5599,70,100));
  assert(progress.due(5600,70,100) && !progress.due(10600,71,100));
  assert(progress.due(20600,71,100) && !progress.due(40000,71,100));
  assert(!progress.due(26000,98,100) && progress.due(35600,99,100));
  transfer::Cadence unknown{UINT32_MAX - 300,0};
  assert(!unknown.due(50,4096,0) && unknown.due(201,8192,0));
  uint32_t suffix=0;
  const char *heading="第六百三十七章 结婴（上）";
  assert(toc::number(heading,&suffix)==637 && !strcmp(heading+suffix," 结婴（上）"));
  assert(toc::number("第２４４６章")==2446);
  assert(toc::number("第两千零八回")==2008);
  assert(toc::number("第十二卷")==0 && toc::number("序言")==0);
  assert(toc::number("第123456789123章")==0);
  std::vector<toc::Range> big, small;
  auto numbered=[](int i) { return i; }; // 卷名 + 第 1 至 2446 章
  toc::split(big,0,2447,100,numbered);
  assert(big.size()==25 && big[6].contains(637) && big[6].low==601 && big[6].high==700);
  toc::split(small,big[6].first,big[6].end,10,numbered);
  assert(small.size()==10 && small[3].contains(637) && small[3].low==631 && small[3].high==640);
  for (int pattern=0; pattern<3; ++pattern) {
    auto num=[pattern](int i) { return pattern==0 ? 0 : pattern==1 ? i%87 : i%113==0 ? 0 : i/2+1; };
    toc::split(big,0,2463,100,num);
    int next=0;
    for (const auto &range : big) {
      assert(range.first==next && range.contains(next));
      toc::split(small,range.first,range.end,10,num);
      for (const auto &part : small) {
        assert(part.first==next && part.end>part.first && part.end-part.first<=15);
        next=part.end;
      }
      assert(next==range.end);
    }
    assert(next==2463);
  }
  assert(move(0, -1, 8, 6, false) == 7);
  assert(move(7, 1, 8, 6, false) == 0);
  assert(move(3, 1, 13, 6, true) == 9);
  assert(move(9, 1, 13, 6, true) == 12);
  assert(move(1, -1, 5, 6, true) == 0);
  assert(move(1, 1, 5, 6, true) == 4);
  assert(move(0, 1, 0, 1, true) == 0);
  for (int n = 1; n <= 50; ++n) for (int i = 0; i < n; ++i)
    for (int d : {-1,1}) for (int step : {1,6,9}) {
      int j = move(i, d, n, step, true);
      assert(j>=0 && j<n);
      assert(move(move(i, d, n, step, false), -d, n, step, false)==i);
    }
  // 目录和菜单跨屏都保留行内位置，到边界时停在端点。
  assert(move(14,-1,38,11,true)==3 && move(14,1,38,11,true)==25);
  assert(move(34,1,38,11,true)==37);
  assert(rows(392,28,21,true)>=7 && rows(692,28,21,false)>=7);
  // 串口设置的非标准时长可原样回选。「关闭」只在末尾出现一次。
  for (int m=0;m<=240;++m) {
    auto steps=sleepTimes(m);
    assert(steps.back()==0);
    assert(std::count(steps.begin(),steps.end(),0)==1);
    assert(std::count(steps.begin(),steps.end(),m)==1);
    assert(std::is_sorted(steps.begin(),steps.end()-1));
  }
  assert(!commit(2,2,false) && !commit(2,4,true) && commit(2,4,false));
  assert(!commit(0,-1,false));
  assert(hour(23,1,0)==1 && hour(0,-1,23)==22 && hour(6,1,7)==8);
  assert(hour(23,6,5)==6 && hour(3,-6,21)==20);
  assert(!confirm(false,false) && !confirm(true,true) && confirm(true,false));
  assert(rows(390,32,22,true)>=6 && rows(710,32,22,false)>=9);
  assert(rows(394,26,20,true)==8);  // 14 到 28 的八档字号同屏
  assert(firstRow(10,11,8)==3 && firstRow(5,6,8)==0);
  for (int n=1; n<=50; ++n) for (int i=0; i<n; ++i) {
    int first=firstRow(i,n,8);
    assert(first>=0 && first<=i && i<first+8);
    if (n>=8) assert(first+8<=n);
  }
  // 08 书脊：横排八册，竖屏两排四册。检查边界、相邻书脊间距和进度区。
  for (int w : {300,400,480,800}) {
    int h=w==300?400:w==400?300:w==480?800:480;
    int cols=w>h ? 8 : 4;
    for (int i=0;i<8;++i) {
      auto s=spine(w,h,i,21);
      assert(s.x>0 && s.y>0 && s.x+s.w<w && s.y+s.h+((w<480)?20:36)<h);
      assert(s.h>0 && s.w>0);
      if (i%cols) {
        auto prev=spine(w,h,i-1,0);
        assert(prev.x+prev.w<s.x && prev.y+prev.h==s.y+s.h);
      }
      if (i>=cols) {
        auto prev=spine(w,h,i-cols,0);
        assert(prev.x==s.x && prev.y+prev.h+((w<480)?20:36)<s.y);
      }
    }
  }
  assert(spine(480,800,0,17).y==113);
  assert(spine(800,480,7,21).y==90);
  assert(spinePrefix("过秦论（上篇）")==sizeof("过秦论")-1);
  assert(spinePrefix("测试(上)")==sizeof("测试")-1);
  assert(spinePrefix("（无名）")==sizeof("（无名）")-1);
  assert(spinePrefix("1984")==4);
  assert(spinePrefix("书名（未完")==sizeof("书名（未完")-1);
  assert(spinePrefix("凡人_1-500章")==sizeof("凡人")-1);
  assert(numericVolume("斗破苍穹1")==sizeof("斗破苍穹")-1);
  assert(numericVolume("斗破苍穹_10")==sizeof("斗破苍穹")-1);
  assert(numericVolume("第10章")==0 && numericVolume("凡人_1-500章")==0);
  assert(numericVolume("1984")==0 && numericVolume("书名")==0);
  assert(rowHeight(396,8,80)==49 && rowHeight(710,3,84)==84);
  for(int h : {215,396,710}) for(int size : {1,3,6,8}) {
    assert(rowHeight(h,size,90)*size<=h);
  }
  for (int n=1; n<=201; ++n) for (int i=0; i<n; ++i) {
    int slot=move(i,1,n,8,false);
    assert(move(slot,-1,n,8,false)==i);
    assert(move(i,1,n,8,true)==(i+8<n ? i+8 : n-1));
  }
  assert(seriesLength("斗破苍穹3")==sizeof("斗破苍穹")-1);
  assert(seriesLength("斗破苍穹_第10卷")==sizeof("斗破苍穹")-1);
  assert(seriesLength("凡人_1-500章")==sizeof("凡人")-1);
  assert(seriesLength("1984")==4);
  assert(seriesLength("西游记")==sizeof("西游记")-1);
  assert(volumeLess("第2卷","第10卷"));
  assert(!volumeLess("卷12","卷3"));
  assert(!volumeLess("3","3"));
  assert(volumeLess("第二卷1-3","第二卷1-12"));
  assert(joinHeading("第46章",458,"第46章",459));
  assert(joinHeading("第二章",10,"第二章",10));
  assert(!joinHeading("第46章",458,"第47章",459));
  assert(!joinHeading("序",2,"序",20));
  assert(!joinHeading("",1,"",2));
  puts("Menu navigation, cancel, unchanged selection, confirmation, hours and layout passed");
}
