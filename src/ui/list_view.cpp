#include "list_view.h"

#include "gfx.h"
#include "menu_logic.h"

static int P(int v) { return gfx::px(v); }  // 尺寸按屏幕缩放

// 行高：竖屏地方多，行距放宽一点，手指（眼睛）好对准；横屏紧一点，一屏多放几项
static int rowH() { return gfx::lineH(Font::Ui) + (gfx::H() > gfx::W() ? P(20) : P(14)); }

int ListView::visibleRows() const {
  int v = ink::available() / rowH();
  return v < 1 ? 1 : v;
}

void ListView::setCursor(int c) {
  int n = count();
  if (n <= 0) { cursor_ = 0; return; }
  cursor_ = constrain(c, 0, n - 1);
}

void ListView::draw() {
  const int W = gfx::W();
  const int rh = rowH();
  const int n = count(), vis = visibleRows();
  const int pages = n ? (n + vis - 1) / vis : 1;
  const int page = cursor_ / vis;

  // 目录页码随章节位置更新。
  String right = titleRight();
  if (pages > 1) right = String(page + 1) + " / " + String(pages);
  ink::heading(title_,right);

  for (int i=page*vis; i<n && i<(page+1)*vis; ++i) {
    ListRow r;
    row(i,r);
    String value = r.marked ? "在读  " + r.value : r.value;
    ink::row(ink::top()+(i-page*vis)*rh+rh/2,rh,r.label,value,i==cursor_);
  }
  if (n == 0) gfx::textCenter(W / 2, ink::top() + rh, "（空）");
  ink::footer(n ? "翻页选择  ·  菜单确认  ·  长按返回" : "长按菜单返回");
}

void ListView::onKey(Key k, Press p) {
  const int n = count(), vis = visibleRows();
  if (k == Key::Menu) {
    if (p == Press::Short && n > 0) select(cursor_);
    else if (p == Press::Long) app::pop();
    return;
  }
  if (n == 0) return;
  int dir = k == Key::Next ? 1 : -1;
  int old = cursor_;
  cursor_ = menu::move(cursor_,dir,n,vis,p!=Press::Short);
  if (cursor_ != old) app::invalidate(Refresh::Partial);
}

// ---------------------------------------------------------------------

void MenuView::add(const String &label, const String &value, Action action, ink::Icon icon) {
  items_.push_back({label, value, action, icon});
}

void MenuView::onShow() {
  items_.clear();
  build();
  cursor_ = max(0, min(cursor_, (int)items_.size() - 1));
  app::invalidate(Refresh::Partial);
}

void MenuView::select(int i) {
  auto action = items_[i].action;  // 回调可能重建本页或退出界面
  if (action) action();
  if (app::top() == this) onShow();
}

int MenuView::visibleRows() const {
  return menu::rows(ink::available(),gfx::lineH(Font::Ui),gfx::lineH(Font::Small),gfx::W()>gfx::H());
}

void MenuView::onKey(Key key, Press press) {
  if (key == Key::Menu) {
    if (press == Press::Long) app::pop();
    else if (press == Press::Short && !items_.empty()) select(cursor_);
    return;
  }
  int next = menu::move(cursor_, key == Key::Next ? 1 : -1, items_.size(), visibleRows(), press != Press::Short);
  if (next != cursor_) {
    cursor_ = next;
    app::invalidate(Refresh::Partial);
  }
}

class ChoiceView final : public MenuView {
 public:
  ChoiceView(const String &title, const std::vector<String> &labels, int active, std::function<void(int)> save,
             const std::vector<String> &notes)
      : MenuView(title), save_(save) {
    active_ = active;
    cursor_ = max(0, active);
    for (size_t i=0;i<labels.size();++i) {
      String value = i<notes.size() ? notes[i] : String();
      if ((int)i==active) value = value.length() ? String("当前  ")+value : String("当前");
      add(labels[i],value);
    }
  }
  const char *name() const override { return "setting-choice"; }
  void onShow() override { app::invalidate(Refresh::Partial); }
 protected:
  void build() override {}
  void select(int i) override {
    auto save = save_;
    bool changed = menu::commit(active_, i, false);
    app::pop(Refresh::Partial);
    if (!changed) return;
    auto parent = app::top();
    save(i);
    if (app::top() == parent) parent->onShow();
  }
 private:
  std::function<void(int)> save_;
};

void MenuView::choose(const String &title, const std::vector<String> &labels, int active,
                      std::function<void(int)> save, const std::vector<String> &notes) {
  if (labels.empty()) { app::toast("没有可选项"); return; }
  app::push(new ChoiceView(title, labels, active, save, notes));
}

void MenuView::draw() {
  const int n=items_.size(), vis=visibleRows();
  const int first=menu::firstRow(cursor_,n,vis);
  const int count=min(n,vis);
  const int rh=ink::rowHeight(count);
  char status[32]={};
  if (n) snprintf(status,sizeof(status),"%02d / %02d",cursor_+1,n);
  ink::heading(title_,status);
  for (int i=0;i<count;++i) {
    const auto &item=items_[first+i];
    ink::row(ink::top()+i*rh+rh/2,rh,item.label,item.value,first+i==cursor_,item.icon);
  }
  ink::footer("翻页选择  ·  菜单确认  ·  长按返回");
}
