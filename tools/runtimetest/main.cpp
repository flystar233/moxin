#include <cstdio>
#include <cstdint>
#include <string>
#include <map>
#include "core/runtime.h"
#include "reader/window.h"

static int failed;
#define CHECK(expr) do { if (!(expr)) { printf("FAIL %d %s\n",__LINE__,#expr); ++failed; } } while(0)

struct Disk {
  std::map<std::string, std::string> files;
  bool fail = false;
  bool exists(const std::string &p) { return files.count(p); }
  bool rename(const std::string &p, const std::string &q) {
    if ((fail && p=="book.part") || !exists(p) || exists(q)) return false;
    files[q]=files.at(p);
    return files.erase(p);
  }
  bool remove(const std::string &p) { return files.erase(p); }
};

struct Source : TextReader {
  uint32_t bytes = 0;
  bool read(uint32_t pos, char *dst, uint32_t n) override {
    bytes += n;
    for (uint32_t i=0; i<n; ++i) dst[i]=char((pos+i)%251);
    return true;
  }
};

int main() {
  using namespace runtime;
  // 朗读中（包括暂停）只认朗读开关，关闭时不能退回到翻页。
  for (int turn = 0; turn <= 1; ++turn) {
    for (int pause = 0; pause <= 1; ++pause) {
      CHECK(tapAction(false, turn, pause) == (turn ? TapAction::TurnPage : TapAction::None));
      CHECK(tapAction(true, turn, pause) == (pause ? TapAction::TogglePause : TapAction::None));
    }
  }
  uint8_t low=0;
  CHECK(!cutoff(low,true) && cutoff(low,true));
  CHECK(!cutoff(low,true)); // 关机中再次采样不能重入
  CHECK(!cutoff(low,false) && low==0);
  CHECK(!cutoff(low,true) && !cutoff(low,false) && !cutoff(low,true));
  // 标准档持续深睡 8 小时：每个十分钟刻度只醒一次，环境随时钟一起刷新。
  int ticks=0, samples=0;
  for (int sec=1; sec<=8*3600;) {
    const int step=interval(0,23,7,sec/3600,true);
    const int delay=wakeSeconds(step,sec/60%60,sec%60);
    if (delay <= 0) break;
    sec+=delay;
    ++ticks;
    if (sampleDue(step,delay/60)) ++samples;
  }
  CHECK(ticks==48 && samples==48);
  const int standard=interval(0,23,7,14,true);
  CHECK(wakeSeconds(standard,20,1)==600);
  CHECK(wakeSeconds(standard,58,35)==86);
  CHECK(sampleDue(standard,2)); // 首次对齐整十分钟，也要更新环境
  CHECK(interval(1,23,7,14,true)==5);
  CHECK(interval(2,23,7,23,true)==30);
  CHECK(interval(2,23,7,6,true)==30);
  CHECK(interval(2,23,7,7,true)==10);
  CHECK(interval(2,10,12,11,true)==30);
  CHECK(interval(2,23,7,3,false)==10);
  CHECK(wakeSeconds(5,58,35)==86 && wakeSeconds(30,30,0)==1801);
  CHECK(sampleDue(5,15) && sampleDue(30,30));
  CHECK(!sampleDue(5,10));
  Progress pending;
  CHECK(!pending.due(30000));
  pending.mark(0xffffff00u);
  CHECK(!pending.due(500));
  pending.mark(3000);
  CHECK(!pending.due(6800) && pending.due(7000));
  pending.clear();
  CHECK(!pending.due(10000));
  int remaining=2;
  int signals=1;
  auto take=[&](){ if (!signals) return false; --signals; return true; };
  CHECK(!join(remaining,take) && remaining==1);
  CHECK(!join(remaining,take) && remaining==1);
  signals=1;
  CHECK(join(remaining,take) && remaining==0);
  Disk d;
  const std::string path="book";
  d.files[path]="old"; d.files["book.part"]="new"; d.fail=true;
  CHECK(!replaceFile(d,path) && d.files[path]=="old");
  d.fail=false;
  CHECK(replaceFile(d,path) && d.files[path]=="new" && d.files.size()==1);
  d.files={{"book.mx-old","old"},{"book.part","new"}};
  CHECK(recoverFile(d,path) && d.files[path]=="old");
  d.files={{"book.mx-old","old"},{"book","new"}};
  CHECK(recoverFile(d,path) && d.files[path]=="new" && d.files.size()==1);
  Source rd;
  TextWindow tw(malloc);
  tw.reset(2048, 128);
  CHECK(!tw.ensure(0, 129, rd));  // 请求超出窗口，不能用缺字的半页冒充成功
  CHECK(!tw.ensure(100, 90, rd) && !tw.covers(100, 90));
  CHECK(!tw.ensure(2100, 2200, rd));
  CHECK(tw.ensure(1, 129, rd) && tw.covers(1, 129));
  CHECK(tw.ensure(2000, 3000, rd) && tw.covers(2000, 2048));
  CHECK(!tw.covers(2100, 2200));
  rd.bytes = 0;
  tw.reset(8u<<20,1u<<20);
  CHECK(tw.ensure(0,4096,rd) && rd.bytes<=262144);
  for (unsigned i=0;i<2000;++i) {
    uint32_t off=i*1024;
    CHECK(tw.ensure(off,off+4096,rd) && tw.covers(off,off+4096));
    CHECK(tw.span().p[off-tw.span().base]==char(off%251));
  }
  CHECK(tw.capacity()>=524288);
  auto old=rd.bytes;
  CHECK(tw.ensure(7000000,7004000,rd) && rd.bytes-old<=262144);
  printf("%d failures\n",failed);
  return failed?1:0;
}
