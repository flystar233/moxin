#pragma once
#include "book.h"

// 阅读操作由主循环调用，切书、重排和保存进度共用当前阅读状态。
namespace reader {
bool applyFont();                  // 按设置载入字库（字体或字号改了以后调）；失败时字库和设置都保持原样
bool openBook(const String &path); // 打开另一本书（失败时原来的书不动）
String openError();
int clearCache();                  // 清缓存后重开当前书。失败返回 -1
bool describeBook(const BookSelection &target, BookDetails &info);
Layout layout();                   // 当前设置和屏幕方向下的版面
// 版面变了（字号、行距、方向）就重新分页，保持读到的位置。showBusy：大书先在屏上弹"正在重新排版"
// （画页面的过程中调用时要传 false，不然提示框会留在画面上）
bool ensureLayout(bool showBusy = true);
void ensureOpen();
void turn(int direction);
void nextChapter();
void prevChapter();
void gotoOffset(uint32_t off);
void saveProgress();
void flushProgress(bool force = true);
}  // namespace reader
