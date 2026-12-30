#include "LoginDialog.h"
#include "core/UserService.h"
#include <QCheckBox>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QPainter>
#include <QTimer>

namespace {
// 用同心圆、滚珠和中心线绘制轴承装配图。坐标随画布短边等比缩放。
class Blueprint final : public QWidget {
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.translate(width()/2,height()/2);
        const double s = qMin(width(),height()) / 300.0;
        p.scale(s,s);
        p.setPen(QPen(QColor("#1e3856"),0.8));
        for (int i=-8; i<=8; ++i) {
            p.drawLine(-155,i*20,155,i*20);
            p.drawLine(i*20,-155,i*20,155);
        }
        p.setPen(QPen(QColor("#5d9ecf"),1,Qt::DashLine));
        p.drawEllipse(QPoint(),132,132);
        p.drawLine(-150,0,150,0); p.drawLine(0,-150,0,150);
        for (int r : {112,106,92,61,48,42}) {
            p.setPen(QPen(QColor("#7ecbff"),r==112 || r==42 ? 2.0 : 1.0));
            p.drawEllipse(QPoint(),r,r);
        }
        for (int i=0;i<12;++i) {
            p.setBrush(QColor("#184279")); p.setPen(QPen(QColor("#73bdff"),1.4));
            p.drawEllipse(QPoint(0,77),15,15);
            p.drawArc(-10,67,20,20,20*16,95*16);
            p.drawLine(0,127,0,137); p.rotate(30);
        }
        p.setPen(QPen(QColor("#44ebd0"),2));
        for (int i=0;i<4;++i) {
            p.drawLine(103,120,120,120); p.drawLine(120,120,120,103); p.rotate(90);
        }
    }
};
}

LoginDialog::LoginDialog(QString mode, QString configError)
{
    setWindowTitle("工业视觉质检系统 · 登录");
    setMinimumSize(820,520);
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(0,0,0,0);
    row->setSpacing(0);
    auto* cover = ui::frame("cover");
    auto* left = new QVBoxLayout(cover);
    left->setContentsMargins(32,38,32,36);
    left->addWidget(ui::label("工业视觉质检系统","title"));
    left->addWidget(ui::label("VISION   /   INSPECTION","muted"));
    left->addWidget(new Blueprint,1);
    left->addWidget(ui::label("01    /    轴承外观检测","muted"));
    row->addWidget(cover,9);
    auto* form = new QVBoxLayout;
    form->setContentsMargins(46,34,46,34);
    form->setSpacing(10);
    row->addLayout(form,11);
    form->addStretch();
    form->addWidget(ui::label("登录工作台","title"));
    auto* role = ui::label(mode + "    ·    登录后自动识别角色","muted");
    form->addWidget(role);
    form->addSpacing(12);
    auto* account = new QLineEdit;
    auto* password = new QLineEdit;
    account->setObjectName("account");
    password->setObjectName("password");
    account->setMaxLength(64);
    account->setPlaceholderText("请输入账号");
    password->setPlaceholderText("请输入密码");
    password->setEchoMode(QLineEdit::Password);
    form->addWidget(ui::label("账号"));
    form->addWidget(account);
    form->addWidget(ui::label("密码"));
    form->addWidget(password);
    auto* setup = new QCheckBox("首次使用，创建管理员账号");
    setup->setObjectName("setup");
    form->addWidget(setup);
    auto* error = ui::label(configError,"error");
    error->setWordWrap(true);
    form->addWidget(error);
    auto* login = ui::button("登录","login");
    login->setProperty("primary",true);
    login->setDefault(true);
    login->setMinimumHeight(26);
    auto* demo = ui::button("离线演示","demo");
    form->addWidget(login);
    form->addWidget(demo);
    form->addStretch();
    connect(setup,&QCheckBox::toggled,this,[login](bool on){
        login->setText(on ? "创建并登录" : "登录");
    });
    connect(demo,&QPushButton::clicked,this,[this] {
        identity_.user.displayName = "演示用户";
        accept();
    });
    connect(login,&QPushButton::clicked,this,[=] {
        const auto name = account->text().trimmed();
        const auto secret = password->text();
        const bool create = setup->isChecked();
        if (name.isEmpty() || secret.isEmpty()) { error->setText("请输入账号和密码"); return; }
        if (!configError.isEmpty()) { error->setText(configError); return; }
        setEnabled(false);
        error->clear();
        login->setText("正在验证…");
        ui::async(this,[=] {
            UserService users;
            if (create) users.bootstrapAdmin(name,name,secret);
            auto session = users.login(name,secret);
            if (!session) throw std::runtime_error("账号或密码错误，或账号已停用");
            return ui::Identity{session,users.profile(*session),mode};
        },[=](const ui::Identity& id,const QString& message) {
            password->clear();
            if (!message.isEmpty()) {
                error->setText(message);
                setup->setChecked(false);
                login->setText("登录");
                setEnabled(true);
                return;
            }
            identity_ = id;
            role->setText(mode + "    ·    " + ui::role(id));
            login->setText("验证通过");
            QTimer::singleShot(350,this,&QDialog::accept);
        });
    });
}
