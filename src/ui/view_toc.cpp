// 目录计数、普通目录和快速找章使用同一份折叠规则。
#include <algorithm>

#include "list_view.h"
#include "menu_logic.h"
#include "toc_index.h"
#include "reader/controller.h"
#include "views.h"

// 目录只折叠相邻且同名的页首标题。保留第一项的起始位置，正文分页与书签不变。
static int collectChapters(std::vector<uint16_t> *rows) {
  static_assert(CHAPTER_MAX<=65535,"目录索引需要更宽的类型");
  const auto &ch=bookChapters();
  int count=0, first=-1;
  for (int i=0;i<(int)ch.size();++i) {
    if (first>=0 && ch[first].tLen==ch[i].tLen) {
      int a=bookPageOf(ch[first].off), b=bookPageOf(ch[i].off);
      if (b-a<=1 && menu::joinHeading(bookChapterTitle(first).c_str(),a,bookChapterTitle(i).c_str(),b)) continue;
    }
    first=i;
    if (rows) rows->push_back(i);
    ++count;
  }
  return count;
}

int tocCount() { return collectChapters(nullptr); }

class TocView : public ListView {
 public:
  explicit TocView(bool quick) : ListView("目录") {
    rows_.reserve(bookChapters().size());
    collectChapters(&rows_);
    const int chapter = bookChapterAt(bookOffset());
    current_ = int(std::upper_bound(rows_.begin(), rows_.end(), chapter) - rows_.begin()) - 1;
    end_ = rows_.size();
    cursor_ = max(0, current_);
    if (quick && end_ >= toc::quickThreshold) {
      initial_ = end_ > 100 ? 100 : 10;
      group(initial_, 0, end_, cursor_);
    }
  }
  const char *name() const override { return "toc"; }
  void onKey(Key k, Press p) override {
    if (k == Key::Menu && p == Press::Long && step_ != initial_) {
      if (!step_) group(10, blockFirst_, blockEnd_, first_ + cursor_);
      else group(100, 0, rows_.size(), ranges_[cursor_].first);
      app::invalidate(Refresh::Partial);
      return;
    }
    ListView::onKey(k,p);
  }

 protected:
  int count() const override { return step_ ? int(ranges_.size()) : end_ - first_; }
  void row(int i, ListRow &r) const override {
    if (step_) {
      const auto &g = ranges_[i];
      r.marked = g.contains(current_);
      if (g.low && g.low < g.high) {
        r.label = "第 " + String(g.low) + " - " + String(g.high) + " 章";
      } else {
        r.label = bookChapterTitle(rows_[g.first]);
      }
      if (!g.low) r.value = String(g.end - g.first) + " 项";
      return;
    }
    int index = first_ + i;
    r.label = bookChapterTitle(rows_[index]);
    if (initial_) {
      uint32_t suffix = 0;
      int number = toc::number(r.label.c_str(), &suffix);
      if (number) {
        String text = r.label.substring(suffix);
        text.trim();
        r.label = String(number) + "  " + text;
      }
    }
    r.value = String(bookPageOf(bookChapters()[rows_[index]].off) + 1);
    r.marked = index == current_;
  }
  void select(int i) override {
    if (step_) {
      const auto g = ranges_[i];
      int focus = g.contains(current_) ? current_ : g.first;
      if (step_ == 100) group(10, g.first, g.end, focus);
      else {
        step_ = 0;
        first_ = g.first;
        end_ = g.end;
        cursor_ = focus - first_;
        title_ = "选择章节";
      }
      app::invalidate(Refresh::Partial);
      return;
    }
    reader::gotoOffset(bookChapters()[rows_[first_ + i]].off);
    app::popToRoot(Refresh::Full);
  }
 private:
  void group(int step, int first, int end, int focus) {
    step_ = step;
    title_ = step == 100 ? "快速找章" : "选择范围";
    if (step == 10) { blockFirst_ = first; blockEnd_ = end; }
    toc::split(ranges_, first, end, step, [this](int i) {
      return toc::number(bookChapterTitle(rows_[i]).c_str());
    });
    cursor_ = 0;
    for (size_t i = 0; i < ranges_.size(); ++i)
      if (ranges_[i].contains(focus)) { cursor_ = i; break; }
  }
  std::vector<uint16_t> rows_;
  std::vector<toc::Range> ranges_;
  int current_ = -1, initial_ = 0, step_ = 0;
  int first_ = 0, end_ = 0, blockFirst_ = 0, blockEnd_ = 0;
};
View *newTocView(bool quick) { return new TocView(quick); }
