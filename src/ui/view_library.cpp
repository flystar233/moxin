// 书库只在进入时读取目录与进度，移动光标只重绘可见书目。
#include <algorithm>
#include "ink.h"
#include "text/utf8.h"
#include "menu_logic.h"
#include "reader/library.h"
#include "views.h"
#include "widgets.h"

namespace {
int P(int v) { return gfx::px(v); }

String progressLabel(int pm) {
  if (pm < 0) return "未读";
  if (pm == 0) return "已打开";
  if (pm >= 1000) return "已读完";
  char buf[16];
  snprintf(buf, sizeof(buf), "%d.%d%%", pm/10, pm%10);
  return buf;
}

// 保留尾部卷号。无论中英文都只在完整字符边界断开。
String shelfTitle(String title, int room, Font font) {
  title.replace('_',' ');
  if (gfx::textW(title,font)<=room) return title;
  int i=title.length(), end=i;
  while (i>0) {
    --i;
    while (i>0 && (title[i]&0xc0)==0x80) --i;
    if (gfx::textW(title.substring(i),font) > room*2/5) break;
    end=i;
  }
  String tail=title.substring(end);
  return gfx::fit(title,font,room-gfx::textW(tail,font))+tail;
}

int baseline(int cy, Font f) {
  return cy+gfx::ascent(f)-gfx::lineH(f)/2;
}

// 书脊底端的短卷标。保留原来的阿拉伯数字及范围，只有单个数字转为中文。
String volumeTag(const String &title,int prefix) {
  String suffix=title.substring(prefix);
  if (!suffix.length()) return suffix;
  if (suffix.startsWith("（") && suffix.endsWith("）"))
    return suffix.substring(3,suffix.length()-3);
  if (suffix.startsWith("(") && suffix.endsWith(")"))
    return suffix.substring(1,suffix.length()-1);
  int start=0;
  while (suffix[start]==' ' || suffix[start]=='_' || suffix[start]=='-') ++start;
  suffix.remove(0,start);
  if (suffix.length()==1 && menu::decimal(suffix[0])) {
    const char *numbers[]={"零","一","二","三","四","五","六","七","八","九"};
    return numbers[suffix[0]-'0'];
  }
  if (suffix.startsWith("第")) suffix.remove(0,3);
  return suffix;
}

// 竖排按码点绘制，超长时保留首尾。返回是否需要在页眉补全标题。
bool drawSpine(int slot,const BookEntry &book,bool active,bool selected,bool series,int pm) {
  int prefix=menu::spinePrefix(book.title.c_str());
  // 孤立的数字尾缀可能属于书名本身。
  if (!series && menu::numericVolume(book.title.c_str())) prefix=book.title.length();
  String title=book.title.substring(0,prefix);
  String tag=volumeTag(book.title,prefix);
  bool range=tag.endsWith("章") && tag.indexOf('-')>=0;
  if (range && !series && active) tag="";
  int lift=book.path==BUILTIN_PATH ? 21 : active ? 17 : tag.length() ? 10 : 0;
  auto s=menu::spine(gfx::W(),gfx::H(),slot,lift);
  int cx=s.x+s.w/2,base=s.y+s.h;
  auto &d=gfx::d();
  uint16_t ink=selected ? EPD_WHITE : EPD_BLACK;
  if (selected) d.fillRect(s.x,s.y,s.w,s.h,EPD_BLACK);
  else for (int n=0;n<P(1);++n) d.drawRect(s.x+n,s.y+n,s.w-2*n,s.h-2*n,EPD_BLACK);
  for (int dy : {P(6),P(8),s.h-P(8)}) d.drawFastHLine(s.x+P(4),s.y+dy,s.w-2*P(4),ink);

  int limit=base-P(15);
  bool extra=false;
  if (active) {
    gfx::textCenter(cx,baseline(base-P(24),Font::Small),"在读",Font::Small,ink);
    limit-=P(18);
  }
  if (tag.length()) {
    if (range) tag.remove(tag.length()-3);
    int room=s.w-P(5);
    extra=gfx::textW(tag,Font::Small)>room;
    gfx::textCenter(cx,baseline(limit-P(9),Font::Small),shelfTitle(tag,room,Font::Small),Font::Small,ink);
    limit-=P(17);
  }

  int count=0;
  for (uint32_t i=0;i<title.length();) {
    uint32_t cp=utf8Next(title.c_str(),title.length(),i);
    if (!isSpaceCp(cp) && cp!='_') ++count;
  }
  int first=s.y+P(26),space=limit-first;
  Font font=(count-1)*P(20)+P(8)<=space ? Font::Ui : Font::Small;
  int step=font==Font::Ui ? P(20) : P(15);
  int cap=max(1,1+(space-gfx::lineH(font)/2)/step);
  int index=0,shown=0;
  for (uint32_t i=0;i<title.length();) {
    uint32_t cp=utf8Next(title.c_str(),title.length(),i);
    if (isSpaceCp(cp) || cp=='_') continue;
    int pos=index++;
    if (count>cap && pos>=cap/2 && pos<count-(cap-1)/2) {
      if (pos!=cap/2) continue;
      cp=0x2026;
    }
    char buf[5]={};
    utf8Encode(cp,buf);
    int y=baseline(first+shown++*step,font);
    gfx::textCenter(cx,y,buf,font,ink);
    if (selected) gfx::textCenter(cx+1,y,buf,font,ink);
  }
  gfx::textCenter(cx,baseline(base+P(15),Font::Small),progressLabel(pm),Font::Small);
  return count>cap || extra;
}

class LibraryView : public View {
 public:
  LibraryView() {
    cardOk_ = libraryScan();
    const auto &books = libraryBooks();
    const String last = bookIsOpen() ? bookPath() : libraryLastPath();
    for (size_t i=0;i<books.size();++i) {
      if (books[i].path == last && (bookIsOpen() || libraryRecentSeq(last) || books[i].permille>=0))
        current_ = i;
    }
    // 只调整书库视图的索引，避免影响串口书号、缓存淘汰和最近阅读记录。
    std::vector<String> names;
    std::vector<int> groups;
    names.reserve(books.size());
    for (size_t i=0;i<books.size();++i) {
      order_.push_back(i);
      names.push_back(books[i].title.substring(0,menu::seriesLength(books[i].title.c_str())));
      int group=i;
      for (size_t j=0;j<i;++j) {
        if (names[j]==names[i]) { group=groups[j]; break; }
      }
      groups.push_back(group);
    }
    series_.resize(books.size(),false);
    for (size_t i=0;i<groups.size();++i) {
      if (groups[i]!=(int)i) series_[i]=series_[groups[i]]=true;
    }
    std::stable_sort(order_.begin(),order_.end(),[&](int a,int b) {
      if (a==b) return false;
      if (a==current_ || b==current_) return a==current_;
      if (books[a].path==BUILTIN_PATH || books[b].path==BUILTIN_PATH)
        return books[b].path==BUILTIN_PATH;
      if (groups[a]!=groups[b]) return groups[a]<groups[b];
      return menu::volumeLess(books[a].title.c_str()+names[a].length(),books[b].title.c_str()+names[b].length());
    });
  }
  const char *name() const override { return "library"; }
  bool acceptsPose() const override { return false; }

  void draw() override {
    const auto &books = libraryBooks();
    const int n = books.size(), per = perPage(), pages = (n+per-1)/per;
    int page = cursor_/per;
    char status[48];
    if (pages>1) snprintf(status,sizeof(status),"%02d / %02d",page+1,pages);
    else if (!cardOk_) snprintf(status,sizeof(status),"未插 TF 卡");
    else snprintf(status,sizeof(status),"藏书  %02d",n);
    ink::heading("书库",status,true);
    if (!n) {
      gfx::textCenter(gfx::W()/2,gfx::H()/2,"把 TXT 或 EPUB 放入 /books",Font::Small);
      return;
    }
    const int first=page*per;
    for (int i=first;i<min(first+per,n);++i) {
      int index=order_[i];
      const auto &book=books[index];
      bool active=index==current_;
      int pm=active && bookIsOpen() && book.path==bookPath() ? bookPermille() : book.permille;
      bool extra=drawSpine(i-first,book,active,i==cursor_,series_[index],pm);
      if (i==cursor_ && extra) {
        int room=gfx::W()-2*(P(36)+gfx::textW(status,Font::Small));
        if (room>P(45)) gfx::textCenter(gfx::W()/2,baseline(ink::top()/2,Font::Small),
                                       shelfTitle(book.title,room,Font::Small),Font::Small);
      }
    }
  }

  void onKey(Key key, Press press) override {
    int n=libraryBooks().size();
    if (key==Key::Menu) {
      if (press==Press::Long) app::pop();
      else if (press==Press::Short && cursor_<n) openAt(cursor_);
      return;
    }
    int next=menu::move(cursor_,key==Key::Next ? 1 : -1,n,perPage(),press!=Press::Short);
    if (next!=cursor_) {
      cursor_=next;
      app::invalidate(Refresh::Partial);
    }
  }

 private:
  static constexpr int perPage() { return 8; }

  void openAt(int i) {
    String path=libraryBooks()[order_[i]].path;
    if (!bookIsOpen() || path!=bookPath()) {
      app::busy("正在打开…");
      if (!reader::openBook(path)) {
        app::toast("打不开这本书", bookError(), 2500);
        return;
      }
    }
    app::enterReading();
  }

  std::vector<bool> series_;
  std::vector<int> order_;
  int cursor_=0, current_=-1;
  bool cardOk_=false;
};
} // namespace

View *newLibraryView() { return new LibraryView(); }
