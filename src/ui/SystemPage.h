#pragma once
#include "UiKit.h"
#include "core/ModuleServices.h"

class QCheckBox;
class QComboBox;
class QDateEdit;
class QLineEdit;
class QStandardItemModel;
class QTabWidget;
class QTableView;

// 系统与日志管理页：用户管理（仅管理员可见）、告警记录查看与处理、操作审计日志查询。
class SystemPage final : public QWidget {
public:
    explicit SystemPage(ui::Identity identity);
    void refresh();

private:
    QWidget* buildUserTab();
    QWidget* buildAlertTab();
    QWidget* buildAuditTab();

    void loadUsers();
    void selectUserRow(int row);
    void clearUserForm();
    void saveUser();
    void resetUserPassword();
    void deleteUser();

    void loadAlerts();
    void acknowledgeAlert();

    void loadAudits(int pageIndex);
    void showError(const QString& text);

    const ui::Identity id_;
    bool isAdmin_ = false;
    QVector<UserInfo> users_;
    QVector<AlertRecord> alerts_;
    QVector<AlertRecord> demoAlerts_;
    QVector<AuditEntry> audits_;
    Id editingUserId_ = 0;
    int auditPage_ = 1;
    static constexpr int AuditPageSize = 30;
    quint64 userReq_ = 0, alertReq_ = 0, auditReq_ = 0;

    QTabWidget* tabs_ = nullptr;
    QLabel* error_ = nullptr;

    // 用户管理（仅管理员）
    QStandardItemModel* userModel_ = nullptr;
    QTableView* userTable_ = nullptr;
    QLineEdit* userAccount_ = nullptr;
    QLineEdit* userDisplay_ = nullptr;
    QLineEdit* userPassword_ = nullptr;
    QComboBox* userRole_ = nullptr;
    QCheckBox* userEnabled_ = nullptr;
    QPushButton* newUserBtn_ = nullptr;
    QPushButton* saveUserBtn_ = nullptr;
    QPushButton* resetPwdBtn_ = nullptr;
    QPushButton* deleteUserBtn_ = nullptr;

    // 告警记录
    QComboBox* alertStatus_ = nullptr;
    QPushButton* alertRefreshBtn_ = nullptr;
    QPushButton* alertAckBtn_ = nullptr;
    QStandardItemModel* alertModel_ = nullptr;
    QTableView* alertTable_ = nullptr;

    // 操作审计日志
    QDateEdit* auditFrom_ = nullptr;
    QDateEdit* auditTo_ = nullptr;
    QPushButton* auditQueryBtn_ = nullptr;
    QPushButton* auditPrevBtn_ = nullptr;
    QPushButton* auditNextBtn_ = nullptr;
    QLabel* auditPageInfo_ = nullptr;
    QStandardItemModel* auditModel_ = nullptr;
    QTableView* auditTable_ = nullptr;
};
