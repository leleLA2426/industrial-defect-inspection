#include "SystemPage.h"
#include "core/UserService.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDateEdit>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QItemSelectionModel>
#include <QJsonDocument>
#include <QLineEdit>
#include <QStandardItemModel>
#include <QTabWidget>
#include <QTableView>
#include <QVBoxLayout>

namespace {
QString roleText(Role r)
{
    return r == Role::Admin ? "管理员" : r == Role::Inspector ? "质检员" : "产线主管";
}

QString alertTypeText(const QString& t)
{
    if (t == "LOW_YIELD") return "低良率告警";
    if (t == "CONSECUTIVE_DEFECT") return "连续缺陷告警";
    return t;
}

QString alertStatusText(const QString& s)
{
    if (s == "PENDING") return "待处理";
    if (s == "SENT") return "已处理";
    if (s == "FAILED") return "推送失败";
    return s;
}

QString formatAlertVal(const QString& type, double value)
{
    if (type == "LOW_YIELD") return QString::number(value * 100.0, 'f', 1) + "%";
    return QString::number(qRound64(value)) + " 件";
}
} // namespace

SystemPage::SystemPage(ui::Identity identity)
    : id_(std::move(identity)),
      isAdmin_(id_.session.has_value() && id_.user.role == Role::Admin)
{
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(22, 20, 22, 20);
    root->setSpacing(12);

    error_ = ui::label("", "error");
    error_->setWordWrap(true);
    error_->hide();
    root->addWidget(error_);

    tabs_ = new QTabWidget;
    tabs_->setObjectName("systemTabs");
    // 严格遵守权限隔离：用户管理标签页仅管理员可见。
    if (isAdmin_) tabs_->addTab(buildUserTab(), "用户管理");
    tabs_->addTab(buildAlertTab(), "告警记录");
    tabs_->addTab(buildAuditTab(), "操作审计日志");
    root->addWidget(tabs_, 1);

    if (!id_.session) {
        const auto now = QDateTime::currentDateTimeUtc();
        demoAlerts_ = {
            {501, 1, 105, "CONSECUTIVE_DEFECT", "IN_APP", "PENDING", "连续不合格件数达到阈值", "", 3, 3, now.addSecs(-180), {}},
            {502, 1, 105, "LOW_YIELD", "IN_APP", "SENT", "检测窗口良率低于阈值", "", 0.88, 0.95, now.addSecs(-600), now.addSecs(-540)}
        };
    }

    refresh();
}

QWidget* SystemPage::buildUserTab()
{
    auto* page = new QWidget;
    page->setObjectName("userAdminTab");
    auto* row = new QHBoxLayout(page);
    row->setContentsMargins(0, 8, 0, 0);
    row->setSpacing(16);

    auto* leftCard = ui::frame();
    auto* left = new QVBoxLayout(leftCard);
    left->setContentsMargins(16, 14, 16, 14);
    left->setSpacing(10);
    auto* head = new QHBoxLayout;
    head->addWidget(ui::label("系统用户列表（逻辑删除已自动过滤）", "section"));
    head->addStretch();
    auto* reload = ui::button("刷新", "userRefresh");
    head->addWidget(reload);
    left->addLayout(head);

    userModel_ = new QStandardItemModel(0, 5, this);
    userModel_->setHorizontalHeaderLabels({"ID", "账号", "姓名", "角色", "状态"});
    userTable_ = new QTableView;
    userTable_->setObjectName("userTable");
    userTable_->setModel(userModel_);
    userTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    userTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
    userTable_->setSelectionMode(QAbstractItemView::SingleSelection);
    userTable_->setAlternatingRowColors(true);
    userTable_->verticalHeader()->setVisible(false);
    userTable_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    userTable_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Fixed);
    userTable_->setColumnWidth(0, 56);
    left->addWidget(userTable_, 1);
    row->addWidget(leftCard, 7);

    auto* rightCard = ui::frame();
    rightCard->setFixedWidth(340);
    auto* right = new QVBoxLayout(rightCard);
    right->setContentsMargins(18, 16, 18, 16);
    right->setSpacing(10);
    right->addWidget(ui::label("账号与角色编辑", "section"));

    auto* form = new QFormLayout;
    form->setHorizontalSpacing(10);
    form->setVerticalSpacing(9);
    userAccount_ = new QLineEdit;
    userAccount_->setObjectName("userAccount");
    userAccount_->setMaxLength(64);
    userAccount_->setPlaceholderText("登录账号");
    userDisplay_ = new QLineEdit;
    userDisplay_->setObjectName("userDisplay");
    userDisplay_->setMaxLength(80);
    userDisplay_->setPlaceholderText("显示姓名");
    userRole_ = new QComboBox;
    userRole_->setObjectName("userRole");
    userRole_->addItem("管理员", int(Role::Admin));
    userRole_->addItem("质检员", int(Role::Inspector));
    userRole_->addItem("产线主管", int(Role::Supervisor));
    userPassword_ = new QLineEdit;
    userPassword_->setObjectName("userPassword");
    userPassword_->setEchoMode(QLineEdit::Password);
    userPassword_->setPlaceholderText("新建必填 / 重置密码时填写");
    userEnabled_ = new QCheckBox("启用账号（允许登录）");
    userEnabled_->setObjectName("userEnabled");
    userEnabled_->setChecked(true);

    form->addRow(ui::label("账号", "muted"), userAccount_);
    form->addRow(ui::label("姓名", "muted"), userDisplay_);
    form->addRow(ui::label("角色", "muted"), userRole_);
    form->addRow(ui::label("密码", "muted"), userPassword_);
    form->addRow(ui::label("状态", "muted"), userEnabled_);
    right->addLayout(form);
    right->addStretch();

    auto* act1 = new QHBoxLayout;
    newUserBtn_ = ui::button("新建账号", "btnNewUser");
    saveUserBtn_ = ui::button("保存用户", "btnSaveUser");
    saveUserBtn_->setProperty("primary", true);
    act1->addWidget(newUserBtn_, 1);
    act1->addWidget(saveUserBtn_, 1);
    right->addLayout(act1);

    auto* act2 = new QHBoxLayout;
    resetPwdBtn_ = ui::button("重置密码", "btnResetPwd");
    deleteUserBtn_ = ui::button("逻辑删除", "btnDeleteUser");
    deleteUserBtn_->setProperty("danger", true);
    act2->addWidget(resetPwdBtn_, 1);
    act2->addWidget(deleteUserBtn_, 1);
    right->addLayout(act2);

    row->addWidget(rightCard);

    connect(reload, &QPushButton::clicked, this, &SystemPage::loadUsers);
    connect(userTable_->selectionModel(), &QItemSelectionModel::currentRowChanged,
            this, [this](const QModelIndex& cur, const QModelIndex&) {
                selectUserRow(cur.isValid() ? cur.row() : -1);
            });
    connect(newUserBtn_, &QPushButton::clicked, this, &SystemPage::clearUserForm);
    connect(saveUserBtn_, &QPushButton::clicked, this, &SystemPage::saveUser);
    connect(resetPwdBtn_, &QPushButton::clicked, this, &SystemPage::resetUserPassword);
    connect(deleteUserBtn_, &QPushButton::clicked, this, &SystemPage::deleteUser);

    clearUserForm();
    return page;
}

QWidget* SystemPage::buildAlertTab()
{
    auto* page = new QWidget;
    auto* card = ui::frame();
    auto* outer = new QVBoxLayout(page);
    outer->setContentsMargins(0, 8, 0, 0);
    outer->addWidget(card, 1);

    auto* box = new QVBoxLayout(card);
    box->setContentsMargins(16, 14, 16, 14);
    box->setSpacing(10);

    auto* bar = new QHBoxLayout;
    bar->setSpacing(10);
    bar->addWidget(ui::label("告警状态", "muted"));
    alertStatus_ = new QComboBox;
    alertStatus_->setObjectName("alertStatus");
    alertStatus_->addItem("全部状态", "");
    alertStatus_->addItem("待处理 (PENDING)", "PENDING");
    alertStatus_->addItem("已处理 (SENT)", "SENT");
    alertStatus_->addItem("推送失败 (FAILED)", "FAILED");
    bar->addWidget(alertStatus_);

    alertRefreshBtn_ = ui::button("刷新告警", "btnAlertRefresh");
    alertAckBtn_ = ui::button("标记已处理", "btnAlertAck");
    alertAckBtn_->setProperty("success", true);
    alertAckBtn_->setEnabled(false);
    bar->addWidget(alertRefreshBtn_);
    bar->addWidget(alertAckBtn_);
    bar->addStretch();
    if (!id_.session) bar->addWidget(ui::label("离线示例告警", "badge"));
    box->addLayout(bar);

    alertModel_ = new QStandardItemModel(0, 8, this);
    alertModel_->setHorizontalHeaderLabels({
        "ID", "任务", "样本号", "告警类型", "观测值 / 阈值", "状态", "触发时间", "告警说明"
    });
    alertTable_ = new QTableView;
    alertTable_->setObjectName("alertTable");
    alertTable_->setModel(alertModel_);
    alertTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    alertTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
    alertTable_->setSelectionMode(QAbstractItemView::SingleSelection);
    alertTable_->setAlternatingRowColors(true);
    alertTable_->verticalHeader()->setVisible(false);
    alertTable_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    alertTable_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Fixed);
    alertTable_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Fixed);
    alertTable_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Fixed);
    alertTable_->setColumnWidth(0, 52);
    alertTable_->setColumnWidth(1, 56);
    alertTable_->setColumnWidth(2, 68);
    box->addWidget(alertTable_, 1);

    connect(alertRefreshBtn_, &QPushButton::clicked, this, &SystemPage::loadAlerts);
    connect(alertStatus_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) { loadAlerts(); });
    connect(alertAckBtn_, &QPushButton::clicked, this, &SystemPage::acknowledgeAlert);
    connect(alertTable_->selectionModel(), &QItemSelectionModel::currentRowChanged,
            this, [this](const QModelIndex& cur, const QModelIndex&) {
                const bool canAck = !id_.session || UserService::allows(id_.user.role, Permission::ManageTasks);
                const bool ok = canAck && cur.isValid() && cur.row() < alerts_.size() &&
                                alerts_[cur.row()].status == "PENDING";
                alertAckBtn_->setEnabled(ok);
            });
    return page;
}

QWidget* SystemPage::buildAuditTab()
{
    auto* page = new QWidget;
    auto* card = ui::frame();
    auto* outer = new QVBoxLayout(page);
    outer->setContentsMargins(0, 8, 0, 0);
    outer->addWidget(card, 1);

    auto* box = new QVBoxLayout(card);
    box->setContentsMargins(16, 14, 16, 14);
    box->setSpacing(10);

    if (!isAdmin_) {
        auto* notice = ui::label(id_.session ? "操作审计日志仅限管理员查看"
                                             : "离线演示模式不记录操作审计日志，请以管理员身份登录后查看", "muted");
        notice->setObjectName("auditRestricted");
        notice->setAlignment(Qt::AlignCenter);
        box->addStretch();
        box->addWidget(notice);
        box->addStretch();
        return page;
    }

    auto* bar = new QHBoxLayout;
    bar->setSpacing(10);
    const QDate todayUtc = QDateTime::currentDateTimeUtc().date();
    bar->addWidget(ui::label("日期 (UTC)", "muted"));
    auditFrom_ = new QDateEdit(todayUtc.addDays(-6));
    auditFrom_->setObjectName("auditFrom");
    auditFrom_->setCalendarPopup(true);
    auditFrom_->setDisplayFormat("yyyy-MM-dd");
    auditTo_ = new QDateEdit(todayUtc);
    auditTo_->setObjectName("auditTo");
    auditTo_->setCalendarPopup(true);
    auditTo_->setDisplayFormat("yyyy-MM-dd");
    bar->addWidget(auditFrom_);
    bar->addWidget(ui::label("至", "muted"));
    bar->addWidget(auditTo_);
    auditQueryBtn_ = ui::button("查询日志", "btnAuditQuery");
    auditQueryBtn_->setProperty("primary", true);
    bar->addWidget(auditQueryBtn_);
    bar->addStretch();
    box->addLayout(bar);

    auditModel_ = new QStandardItemModel(0, 7, this);
    auditModel_->setHorizontalHeaderLabels({"ID", "操作时间", "用户ID", "动作", "目标对象", "结果", "脱敏摘要"});
    auditTable_ = new QTableView;
    auditTable_->setObjectName("auditTable");
    auditTable_->setModel(auditModel_);
    auditTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    auditTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
    auditTable_->setSelectionMode(QAbstractItemView::SingleSelection);
    auditTable_->setAlternatingRowColors(true);
    auditTable_->verticalHeader()->setVisible(false);
    auditTable_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    auditTable_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Fixed);
    auditTable_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Fixed);
    auditTable_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Fixed);
    auditTable_->setColumnWidth(0, 52);
    auditTable_->setColumnWidth(1, 142);
    auditTable_->setColumnWidth(2, 64);
    box->addWidget(auditTable_, 1);

    auto* pager = new QHBoxLayout;
    auditPageInfo_ = ui::label("第 1 页", "muted");
    auditPrevBtn_ = ui::button("上一页", "auditPrev");
    auditNextBtn_ = ui::button("下一页", "auditNext");
    pager->addWidget(auditPageInfo_);
    pager->addStretch();
    pager->addWidget(auditPrevBtn_);
    pager->addWidget(auditNextBtn_);
    box->addLayout(pager);

    connect(auditQueryBtn_, &QPushButton::clicked, this, [this] { loadAudits(1); });
    connect(auditPrevBtn_, &QPushButton::clicked, this, [this] { if (auditPage_ > 1) loadAudits(auditPage_ - 1); });
    connect(auditNextBtn_, &QPushButton::clicked, this, [this] { loadAudits(auditPage_ + 1); });
    return page;
}

void SystemPage::showError(const QString& text)
{
    error_->setText(text);
    error_->setVisible(!text.isEmpty());
}

void SystemPage::refresh()
{
    showError({});
    if (isAdmin_) {
        loadUsers();
        loadAudits(1);
    }
    loadAlerts();
}

void SystemPage::loadUsers()
{
    if (!isAdmin_) return;
    const quint64 token = ++userReq_;
    ui::async(this, [s = *id_.session] { return UserService().list(s, 1, 200); },
        [this, token](const QVector<UserInfo>& rows, const QString& err) {
            if (token != userReq_) return;
            if (!err.isEmpty()) { showError(err); return; }
            users_ = rows;
            userModel_->removeRows(0, userModel_->rowCount());
            int selectIdx = -1;
            for (int i = 0; i < users_.size(); ++i) {
                const auto& u = users_[i];
                if (u.id == editingUserId_) selectIdx = i;
                QList<QStandardItem*> cols;
                cols << new QStandardItem(QString::number(u.id))
                     << new QStandardItem(u.username)
                     << new QStandardItem(u.displayName)
                     << new QStandardItem(roleText(u.role))
                     << new QStandardItem(u.enabled ? "启用" : "停用");
                for (auto* c : cols) c->setTextAlignment(Qt::AlignCenter);
                userModel_->appendRow(cols);
            }
            if (selectIdx >= 0) userTable_->selectRow(selectIdx);
            else if (!users_.isEmpty()) userTable_->selectRow(0);
            else clearUserForm();
        });
}

void SystemPage::selectUserRow(int row)
{
    if (!isAdmin_ || row < 0 || row >= users_.size()) {
        clearUserForm();
        return;
    }
    const auto& u = users_[row];
    editingUserId_ = u.id;
    userAccount_->setText(u.username);
    userDisplay_->setText(u.displayName);
    const int idx = userRole_->findData(int(u.role));
    if (idx >= 0) userRole_->setCurrentIndex(idx);
    userEnabled_->setChecked(u.enabled);
    userPassword_->clear();
    const bool self = id_.session && u.id == id_.session->id();
    resetPwdBtn_->setEnabled(true);
    deleteUserBtn_->setEnabled(!self);
}

void SystemPage::clearUserForm()
{
    if (!isAdmin_) return;
    editingUserId_ = 0;
    userAccount_->clear();
    userDisplay_->clear();
    userPassword_->clear();
    userRole_->setCurrentIndex(1); // 默认质检员
    userEnabled_->setChecked(true);
    resetPwdBtn_->setEnabled(false);
    deleteUserBtn_->setEnabled(false);
}

void SystemPage::saveUser()
{
    if (!isAdmin_) return;
    showError({});
    UserFields f;
    f.username = userAccount_->text().trimmed();
    f.displayName = userDisplay_->text().trimmed();
    f.role = Role(userRole_->currentData().toInt());
    f.enabled = userEnabled_->isChecked();
    const QString pwd = userPassword_->text();
    if (f.username.isEmpty() || f.displayName.isEmpty()) {
        showError("请填写账号和显示姓名");
        return;
    }
    if (editingUserId_ == 0 && pwd.isEmpty()) {
        showError("新建用户必须设置初始密码");
        return;
    }
    const Id target = editingUserId_;
    saveUserBtn_->setEnabled(false);
    ui::async(this, [s = *id_.session, target, f, pwd] {
        UserService svc;
        if (target == 0) return svc.create(s, f, pwd);
        svc.update(s, target, f);
        return target;
    }, [this](Id savedId, const QString& err) {
        saveUserBtn_->setEnabled(true);
        userPassword_->clear();
        if (!err.isEmpty()) { showError(err); return; }
        editingUserId_ = savedId;
        loadUsers();
        loadAudits(1);
    });
}

void SystemPage::resetUserPassword()
{
    if (!isAdmin_ || editingUserId_ == 0) return;
    const QString pwd = userPassword_->text();
    if (pwd.isEmpty()) { showError("请在密码框输入新密码后再点击重置密码"); return; }
    showError({});
    const Id target = editingUserId_;
    resetPwdBtn_->setEnabled(false);
    ui::async(this, [s = *id_.session, target, pwd] {
        UserService().resetPassword(s, target, pwd);
        return true;
    }, [this](bool, const QString& err) {
        resetPwdBtn_->setEnabled(true);
        userPassword_->clear();
        if (!err.isEmpty()) { showError(err); return; }
        loadAudits(1);
    });
}

void SystemPage::deleteUser()
{
    if (!isAdmin_ || editingUserId_ == 0) return;
    showError({});
    const Id target = editingUserId_;
    deleteUserBtn_->setEnabled(false);
    ui::async(this, [s = *id_.session, target] {
        UserService().remove(s, target);
        return true;
    }, [this](bool, const QString& err) {
        if (!err.isEmpty()) { showError(err); deleteUserBtn_->setEnabled(true); return; }
        editingUserId_ = 0;
        loadUsers();
        loadAudits(1);
    });
}

void SystemPage::loadAlerts()
{
    const QString status = alertStatus_->currentData().toString();
    auto render = [this](const QVector<AlertRecord>& rows) {
        alerts_ = rows;
        alertModel_->removeRows(0, alertModel_->rowCount());
        for (const auto& a : alerts_) {
            QList<QStandardItem*> cols;
            cols << new QStandardItem(QString::number(a.id))
                 << new QStandardItem(QString::number(a.taskId))
                 << new QStandardItem(QString::number(a.sampleNo))
                 << new QStandardItem(alertTypeText(a.type))
                 << new QStandardItem(formatAlertVal(a.type, a.observed) + " / " + formatAlertVal(a.type, a.threshold))
                 << new QStandardItem(alertStatusText(a.status))
                 << new QStandardItem(a.triggeredAt.toLocalTime().toString("MM-dd HH:mm:ss"))
                 << new QStandardItem(a.message);
            for (auto* c : cols) c->setTextAlignment(Qt::AlignCenter);
            alertModel_->appendRow(cols);
        }
        alertAckBtn_->setEnabled(false);
        if (!alerts_.isEmpty()) alertTable_->selectRow(0);
    };

    if (!id_.session) {
        QVector<AlertRecord> filtered;
        for (const auto& a : demoAlerts_)
            if (status.isEmpty() || a.status == status) filtered.append(a);
        render(filtered);
        return;
    }
    const quint64 token = ++alertReq_;
    ui::async(this, [s = *id_.session, status] { return AlertService().list(s, status, 200); },
        [this, token, render](const QVector<AlertRecord>& rows, const QString& err) {
            if (token != alertReq_) return;
            if (!err.isEmpty()) { showError(err); return; }
            render(rows);
        });
}

void SystemPage::acknowledgeAlert()
{
    const auto idx = alertTable_->currentIndex();
    if (!idx.isValid() || idx.row() >= alerts_.size()) return;
    const Id alertId = alerts_[idx.row()].id;
    showError({});
    if (!id_.session) {
        for (auto& a : demoAlerts_) if (a.id == alertId) a.status = "SENT";
        loadAlerts();
        return;
    }
    alertAckBtn_->setEnabled(false);
    ui::async(this, [s = *id_.session, alertId] {
        AlertService().markSent(s, alertId);
        return true;
    }, [this](bool, const QString& err) {
        if (!err.isEmpty()) { showError(err); return; }
        loadAlerts();
        if (isAdmin_) loadAudits(1);
    });
}

void SystemPage::loadAudits(int pageIndex)
{
    if (!isAdmin_ || !auditFrom_ || !auditTo_) return;
    const QDate fromDate = auditFrom_->date();
    const QDate toDate = auditTo_->date();
    if (fromDate > toDate) { showError("审计查询起始日期不能晚于结束日期"); return; }
    auditPage_ = qMax(1, pageIndex);
    const QDateTime fromUtc(fromDate, QTime(0, 0, 0), Qt::UTC);
    const QDateTime untilUtc(toDate.addDays(1), QTime(0, 0, 0), Qt::UTC);
    const int p = auditPage_;
    const quint64 token = ++auditReq_;
    ui::async(this, [s = *id_.session, fromUtc, untilUtc, p] {
        return LogService().page(s, fromUtc, untilUtc, p, AuditPageSize);
    }, [this, token](const QVector<AuditEntry>& rows, const QString& err) {
        if (token != auditReq_) return;
        if (!err.isEmpty()) { showError(err); return; }
        audits_ = rows;
        auditModel_->removeRows(0, auditModel_->rowCount());
        for (const auto& e : audits_) {
            const QString target = e.targetId ? QString("%1 #%2").arg(e.targetType).arg(e.targetId) : e.targetType;
            const QString detail = e.detail.isEmpty() ? "—"
                : QString::fromUtf8(QJsonDocument(e.detail).toJson(QJsonDocument::Compact));
            QList<QStandardItem*> cols;
            cols << new QStandardItem(QString::number(e.id))
                 << new QStandardItem(e.operatedAt.toLocalTime().toString("MM-dd HH:mm:ss"))
                 << new QStandardItem(e.userId ? QString::number(e.userId) : "—")
                 << new QStandardItem(e.action)
                 << new QStandardItem(target)
                 << new QStandardItem(e.result == "SUCCESS" ? "成功" : "失败")
                 << new QStandardItem(detail);
            for (int c = 0; c < 6; ++c) cols[c]->setTextAlignment(Qt::AlignCenter);
            auditModel_->appendRow(cols);
        }
        auditPageInfo_->setText(QString("第 %1 页 · 本页 %2 条").arg(auditPage_).arg(audits_.size()));
        auditPrevBtn_->setEnabled(auditPage_ > 1);
        auditNextBtn_->setEnabled(audits_.size() == AuditPageSize);
    });
}
