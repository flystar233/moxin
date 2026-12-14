#pragma once
// 所有界面的创建函数。界面对象由 app 的界面栈管理（push 之后不用自己 delete）。
#include <Arduino.h>

#include <functional>

#include "app/app.h"

// 根界面
View *newDeskView();
View *newReaderView();

// 菜单
View *newReaderMenu();
View *newDeskMenu();
View *newReadingSettings();
View *newVoiceSettings();
View *newSystemSettings();
View *newLibraryView();
View *newBookActionsView(const String &path, std::function<void()> refreshShelf);
View *newTocView(bool quick = false);
int tocCount();                    // 折叠相邻重复标题后的章节数

// 其他
View *newJumpView();
View *newInfoView();
View *newCalView();
View *newWifiSetupView();
View *newTransferView();
View *newWifiMenu();
View *newMessageView(const String &line1, const String &line2, uint32_t autoCloseMs);
View *newConfirmView(const String &title, const String &line, std::function<void()> onYes);

// 直接画（不是界面）
void drawShutdownScreen(const char *reason);
void drawBusyBox(const char *msg);
void bootBanner(const char *msg);  // 刚上电、不知道屏上是什么：只重刷提示框那一块
