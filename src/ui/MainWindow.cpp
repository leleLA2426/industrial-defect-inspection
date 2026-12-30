#include "MainWindow.h"
#include "DefectPage.h"
#include "LivePage.h"
#include "SimulatePage.h"
#include "StatsPage.h"
#include <QButtonGroup>
#include <QHBoxLayout>
#include <QStackedWidget>
#include <QTimer>
#include <QScreen>

MainWindow::MainWindow(const ui::Identity& id)
{
    setWindowTitle("工业视觉质检系统");
    const QSize target(1360,840);
    if (auto* screen = QApplication::primaryScreen())
        resize(target.boundedTo(screen->availableSize()-QSize(40,70)));
    else
        resize(target);
    auto* root = new QWidget;
    setCentralWidget(root);
    auto* row = new QHBoxLayout(root);
    row->setContentsMargins(0,0,0,0); row->setSpacing(0);
    auto* side = ui::frame("sidebar");
    side->setFixedWidth(208);
    row->addWidget(side);
    auto* nav = new QVBoxLayout(side);
    nav->setContentsMargins(14,26,14,20);
    nav->setSpacing(7);
    auto* brand = new QHBoxLayout;
    auto* logo = ui::label("");
    logo->setPixmap(ui::icon(0,"#55d7ff").pixmap(36,36));
    brand->addSpacing(6);
    brand->addWidget(logo);
    brand->addWidget(ui::label("工业视觉质检","brand"),1);
    nav->addLayout(brand);
    nav->addSpacing(33);
    auto* content = new QVBoxLayout;
    row->addLayout(content,1);
    auto* head = ui::frame("header");
    auto* header = new QHBoxLayout(head);
    header->setContentsMargins(26,16,24,16);
    auto* title = ui::label("实时检测","title");
    header->addWidget(title);
    header->addStretch();
    auto* clock = ui::label("","muted");
    auto* timer = new QTimer(this);
    auto tick = [clock]{ clock->setText(QDateTime::currentDateTime().toString("yyyy-MM-dd    HH:mm:ss")); };
    connect(timer,&QTimer::timeout,this,tick);
    tick(); timer->start(1000);
    header->addWidget(clock);
    header->addSpacing(16);
    header->addWidget(ui::label(id.mode,id.session ? "ok" : "badge"));
    content->addWidget(head);
    auto* pages = new QStackedWidget;
    pages->setObjectName("pages");
    content->addWidget(pages,1);
    const QStringList names{"实时检测","虚拟模拟压测","缺陷追溯与复核","良率统计看板","产线与任务管理","系统与日志管理"};
    auto* group = new QButtonGroup(this);
    auto* defects = new DefectReviewPage(id);
    auto* stats = new StatsPage(id);
    for (int i=0;i<names.size();++i) {
        if (i==0 || i==4) {
            if (i) nav->addSpacing(24);
            nav->addWidget(ui::label(i ? "   管理" : "   工作台","muted"));
        }
        const char* navId = i==0 ? "navLive" : i==1 ? "navSim" : i==2 ? "navDefect"
                          : i==3 ? "navStats" : i==4 ? "navTask" : "navSystem";
        auto* item = ui::button("  "+names[i], navId);
        item->setProperty("navItem",true);
        item->setIcon(ui::icon(i)); item->setIconSize(QSize(20,20));
        item->setCheckable(true); item->setChecked(i==0);
        group->addButton(item,i);
        nav->addWidget(item);
        if (i==0) pages->addWidget(new LivePage(id));
        else if (i==1) pages->addWidget(new SimulatePage(id));
        else if (i==2) pages->addWidget(defects);
        else if (i==3) pages->addWidget(stats);
        else {
            auto* page = new QWidget;
            auto* holder = new QVBoxLayout(page);
            holder->setAlignment(Qt::AlignCenter);
            holder->addWidget(ui::label(names[i],"section"),0,Qt::AlignCenter);
            QString text = "该页面将在后续批次接入";
            if (i==5 && id.session && id.user.role==Role::Admin)
                text = "用户管理、告警与审计将在后续批次接入";
            holder->addWidget(ui::label(text,"muted"),0,Qt::AlignCenter);
            pages->addWidget(page);
        }
    }
    connect(group,QOverload<int>::of(&QButtonGroup::buttonClicked),this,[=](int i){
        title->setText(names[i]);
        pages->setCurrentIndex(i);
        if (i==2) defects->refresh();
        if (i==3) stats->refresh();
    });
    nav->addStretch();
    auto* user = ui::label("   "+id.user.displayName,"section");
    user->setMinimumWidth(0);
    user->setToolTip(id.user.displayName);
    nav->addWidget(user);
    nav->addWidget(ui::label("    "+ui::role(id),"muted"));
    auto* exit = ui::button("退出登录");
    exit->setProperty("navItem",true);
    nav->addWidget(exit);
    connect(exit,&QPushButton::clicked,this,[this]{ logout_=true; close(); });
}
