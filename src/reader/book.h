#pragma once
// 当前打开的书。
//
// 第一次打开一本书时"导入"：TXT（UTF-8 / GBK / UTF-16）、EPUB 都转成统一的 UTF-8 正文，存进卡上的缓存
// （/.reader/<编号>.txt），同时扫出目录信息（章节、标题段）存成 .bkm。以后再打开直接读缓存，书改了才重新导入。
// 分页表按版面（字体、字号、行距、边距）存成 .pg，换回同样的版面不用再排。
//
// 以当前页为中心，顺读按需增大，跳转时缩回小窗口。
#include <Arduino.h>

#include <vector>

#include "text_types.h"

bool bookOpen(const String &path, const Layout &layout);  // 导入 TXT 时按当前版面同步分页
bool bookIsOpen();
void bookSpeechMode(bool active);
String bookPath();
String bookTitle();
String bookError();                 // 打开或删除失败的原因，删除成功时可能有清理提示
String bookInfo();                  // 编码、大小，给"关于"和串口用
uint32_t bookSize();                // 正文总字节数
String bookAuthor();
uint32_t bookFileSize();            // 原书文件字节数
uint32_t bookCharacterCount();      // 不计空白，含标点，旧缓存读失败返回 UINT32_MAX
// 调用前须停止朗读。只删除确认过且仍打开的原书，成功后关闭本书。
bool bookDeleteCurrent(const String &confirmedPath);

// 按路径和原文件指纹绑定书库操作，不保存会随重排变化的下标。
struct BookSelection {
  String path;
  BookStamp source;
  bool current = false;
};
struct BookDetails {
  String title, author;
  uint32_t characters = 0;
  int chapters = 0, page = 0, pages = 0, permille = -1;
};
bool bookSelect(const String &path, BookSelection &target);
// 查看时仅使用独立的目录和分页表，不切书、不写进度。
bool bookDescribe(const BookSelection &target, const Layout &layout, BookDetails &info);
// 删除在读书前由调用方停止朗读，其他书不影响当前阅读和朗读。
bool bookDeleteSelected(const BookSelection &target);

// 正文里 [off, off + len) 这一段（只在 bookPageLines 刚排过的那一页范围内保证有效）
const char *bookSpan(uint32_t off, uint32_t len);
// 正文里 [off, off + len) 这一段，需要时把阅读窗口移过去（主线程调用，语音朗读取句子用）。
// 返回的指针在下一次取窗口之前有效；off 越界或内存不够返回 nullptr
const char *bookTextAt(uint32_t off, uint32_t len);

const std::vector<Chapter> &bookChapters();
int bookChapterAt(uint32_t off);    // off 所在的章，-1 = 第一章之前
String bookChapterTitle(int i);

// 分页：keepOffset 所在的那一页作为当前页（有缓存直接读，没有就排一遍全书并存起来）
void bookPaginate(const Layout &L, uint32_t keepOffset);
bool bookPaginatedWith(const Layout &L);
int bookPageCount();
int bookPage();
void bookSetPage(int p);            // 越界截到首页 / 末页
int bookPageOf(uint32_t off);
uint32_t bookOffset();              // 当前页起点
uint32_t bookReadingPosition();     // 保存、换版面时使用，连续换字号不向前漂移
int bookPermille();                 // 读到千分之几
int bookPageLines(int p, TextLine *out, int maxLines);  // 读卡失败返回 -1

// 导入、排版这种要几秒的事，过程中报进度（界面画个提示框）。what = "正在导入" / "正在排版"
typedef void (*BookProgressFn)(const char *what, int percent);
void bookSetProgress(BookProgressFn fn);

// 删掉卡上的阅读缓存（全部重新导入）；返回删了几个文件，失败返回 -1
int bookCacheClear();
