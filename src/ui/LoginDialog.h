#pragma once
#include "UiKit.h"
#include <QDialog>

// 首次配置和日常登录共用认证服务。角色来自认证结果，不能在客户端自选。
class LoginDialog final : public QDialog {
public:
    explicit LoginDialog(QString mode = "MySQL", QString configError = {});
    const ui::Identity& identity() const { return identity_; }
private:
    ui::Identity identity_;
};
