#pragma once
// 列表界面：菜单、书库、目录都用它。只画看得见的那一页，几千章的目录也不占内存。
// 按键：上一页 / 下一页移动光标（长按翻一屏），菜单键确定，长按菜单返回。
#include <Arduino.h>

#include <functional>
#include <vector>

#include "app/app.h"
#include "ink.h"

struct ListRow {
  String label;
  String value;     // 靠右显示（"18"、"开"、"37%"）
  bool marked = false;  // 正在阅读的章节
};

class ListView : public View {
 public:
  explicit ListView(const String &title) : title_(title) {}
  void draw() override;
  void onKey(Key k, Press p) override;

 protected:
  virtual int count() const = 0;
  virtual void row(int i, ListRow &r) const = 0;
  virtual void select(int i) = 0;
  virtual String titleRight() const { return ""; }
  int visibleRows() const;
  void setCursor(int c);
  String title_;
  int cursor_ = 0;
};

// 设置、快捷菜单和选项列表。进入页面和确认后生成快照，移动光标只重绘。
struct MenuItem {
  String label, value;
  std::function<void()> action;
  ink::Icon icon;
};

class MenuView : public View {
 public:
  explicit MenuView(const String &title) : title_(title) {}
  void draw() override;
  void onKey(Key k, Press p) override;
  void onShow() override;
  bool acceptsPose() const override { return false; }

 protected:
  using Action = std::function<void()>;
  virtual void build() = 0;
  virtual void select(int i);
  void add(const String &label, const String &value, Action action = nullptr,
           ink::Icon icon = ink::Icon::None);
  void choose(const String &title, const std::vector<String> &labels, int active,
              std::function<void(int)> save,
              const std::vector<String> &notes = {});
  int visibleRows() const;
  String title_;
  int cursor_ = 0;
  int active_ = -1;  // 选项列表的已生效项，与光标分开
  std::vector<MenuItem> items_;
};
