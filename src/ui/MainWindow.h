#pragma once
#include "UiKit.h"
#include <QMainWindow>

// 主窗口拥有页面栈。各页只接收当前登录身份，不共享数据库连接。
class MainWindow final : public QMainWindow {
public:
    explicit MainWindow(const ui::Identity& identity);
    bool logoutRequested() const { return logout_; }
private:
    bool logout_ = false;
};
