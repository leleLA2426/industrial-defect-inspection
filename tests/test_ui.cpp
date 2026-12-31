#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTableView>
#include <QTemporaryDir>
#include <QThread>
#include <QThreadPool>
#include <QUuid>
#include <QtCharts/QBarSeries>
#include <QtCharts/QChart>
#include <QtCharts/QChartView>
#include <QtCharts/QPieSeries>
#include <iostream>
#include <stdexcept>
#include "dao/DBManager.h"
#include "ui/DefectPage.h"
#include "ui/LivePage.h"
#include "ui/LoginDialog.h"
#include "ui/MainWindow.h"
#include "ui/SimulatePage.h"
#include "ui/UiKit.h"

QT_CHARTS_USE_NAMESPACE

namespace {
void check(bool ok, const char* message)
{
    if (!ok) throw std::runtime_error(message);
}

template<class T> T* child(QWidget& root, const char* name)
{
    auto* p = root.findChild<T*>(QString::fromLatin1(name));
    if (!p) throw std::runtime_error(name);
    return p;
}

template<class F> void waitFor(F ready, const char* stage)
{
    QElapsedTimer t;
    t.start();
    while (!ready() && t.elapsed() < 15000) {
        QApplication::processEvents();
        QThread::msleep(10);
    }
    check(ready(), stage);
}

void capture(QWidget& window, const QString& file)
{
    QApplication::processEvents();
    if (qEnvironmentVariableIsSet("INSPECTION_SCREENSHOTS")) {
        QDir().mkpath("screenshots");
        check(window.grab().save("screenshots/" + file + ".png"), "截图失败");
    }
}

bool hasSeriesType(QChartView* view, QAbstractSeries::SeriesType type)
{
    if (!view || !view->chart()) return false;
    for (auto* s : view->chart()->series())
        if (s->type() == type) return true;
    return false;
}
} // namespace

int main(int argc, char** argv) try
{
    QStandardPaths::setTestModeEnabled(true);
    QApplication app(argc, argv);
    app.setApplicationName("DefectInspectionUiTest");
    ui::applyStyle(app);
    check(app.styleSheet().contains("navItem"), "未加载独立 QSS 样式表");

    // 配置独立临时 SQLite 文件，先验证离线演示模式绝不读写生产表。
    QTemporaryDir tempDir;
    check(tempDir.isValid(), "无法创建临时测试目录");
    DBConfig cfg;
    cfg.driver = "QSQLITE";
    cfg.database = tempDir.filePath("ui-e2e.sqlite");
    DBManager::instance().configure(cfg);

    // 第一段：离线演示模式（登录拦截、六页框架、后台推理、阈值联动、看板饼图/柱状图切换、紧凑布局）
    {
        LoginDialog login("SQLite");
        login.show();
        capture(login, "login");
        check(child<QLineEdit>(login, "password")->echoMode() == QLineEdit::Password, "密码应隐藏");
        child<QPushButton>(login, "login")->click();
        check(login.result() != QDialog::Accepted, "空账号不得进入系统");
        child<QPushButton>(login, "demo")->click();
        check(login.result() == QDialog::Accepted && !login.identity().session, "演示模式不能获得会话");

        MainWindow window(login.identity());
        window.resize(1360, 840);
        window.show();
        auto* pages = child<QStackedWidget>(window, "pages");
        check(pages->count() == 6, "缺少功能页面");
        check(!child<QCheckBox>(window, "save")->isVisible(), "演示模式不应显示入库开关");

        auto* start = child<QPushButton>(window, "start");
        auto* stop = child<QPushButton>(window, "stop");
        waitFor([&] { return start->isEnabled(); }, "演示实时页就绪超时");
        capture(window, "ready");
        start->click();
        auto* count = child<QLabel>(window, "inspected");
        waitFor([&] { return count->text().toInt() >= 5; }, "演示检测帧数超时");
        check(!start->isEnabled() && stop->isEnabled(), "检测状态切换失败");
        capture(window, "live");
        child<QSlider>(window, "threshold")->setValue(99);
        check(child<QLabel>(window, "thresholdValue")->text().contains("99"), "阈值未联动");
        stop->click();
        waitFor([&] { return start->isEnabled() && !stop->isEnabled(); }, "演示停止检测超时");
        if (ui::steelAvailable()) {
            auto* source=child<QComboBox>(window,"liveSource");
            source->setCurrentIndex(3);
            check(child<QSlider>(window,"threshold")->value()==25,"钢材模型阈值错误");
            start->click();
            waitFor([&]{ return count->text().toInt()>=3; },"钢材模型推理失败");
            check(child<QLabel>(window,"liveFile")->text().contains("/ 360"),"缺少钢材回放进度");
            capture(window,"steel");
            stop->click();
            waitFor([&]{ return start->isEnabled(); },"钢材模型停止超时");
            source->setCurrentIndex(0);
        }

        child<QPushButton>(window, "navStats")->click();
        check(pages->currentIndex() == 3, "看板导航失败");
        waitFor([&] { return window.findChildren<QChartView*>().size() >= 2; }, "演示看板图表超时");
        auto* catView = child<QChartView>(window, "categoryChart");
        auto* trendView = child<QChartView>(window, "trendChart");
        check(hasSeriesType(catView, QAbstractSeries::SeriesTypePie), "看板默认应显示饼图");
        check(hasSeriesType(trendView, QAbstractSeries::SeriesTypeLine), "看板缺少良率折线图");
        check(child<QLabel>(window, "statsTotal")->text().toLongLong() > 0, "演示看板总数异常");
        capture(window, "dashboard");
        child<QPushButton>(window, "barMode")->click();
        check(hasSeriesType(catView, QAbstractSeries::SeriesTypeBar), "看板未切换为柱状图");
        capture(window, "dashboard-bars");

        // 虚拟模拟压测页：运行基线+扰动压测并导出 CSV
        child<QPushButton>(window, "navSim")->click();
        check(pages->currentIndex() == 1, "虚拟压测导航失败");
        child<QSpinBox>(window, "simFpsInput")->setValue(0);
        child<QSpinBox>(window, "simRepeats")->setValue(2);
        auto* simStart = child<QPushButton>(window, "simStart");
        auto* simExport = child<QPushButton>(window, "simExport");
        auto* simTable = child<QTableView>(window, "simTable");
        simStart->click();
        waitFor([&] { return simStart->isEnabled() && simTable->model()->rowCount() == 2; }, "虚拟压测运行超时");
        check(simExport->isEnabled(), "压测完成后导出按钮应可用");
        capture(window, "simulate");
        auto* simPage = dynamic_cast<SimulatePage*>(pages->widget(1));
        check(simPage != nullptr, "缺少 SimulatePage");
        const QString csvPath = tempDir.filePath("summary_export.csv");
        check(simPage->exportSummaryCsv(csvPath), "压测 CSV 导出失败");
        QFile csvFile(csvPath);
        check(csvFile.open(QIODevice::ReadOnly), "导出的 CSV 无法读取");
        const QString csvBody = QString::fromUtf8(csvFile.readAll());
        check(csvBody.contains("基线工况") && csvBody.contains("扰动工况"), "导出 CSV 缺少工况记录");

        // 缺陷追溯与复核页（离线演示模式）
        child<QPushButton>(window, "navDefect")->click();
        check(pages->currentIndex() == 2, "缺陷追溯导航失败");
        auto* defectTable = child<QTableView>(window, "defectTable");
        check(defectTable->model()->rowCount() >= 3, "演示缺陷列表为空");
        capture(window, "defects");
        child<QPushButton>(window, "btnConfirm")->click();
        check(child<QLabel>(window, "defectReviewBadge")->text().contains("已确认"), "演示复核状态未更新");

        // 演示模式下系统页隐藏用户管理标签页
        child<QPushButton>(window, "navSystem")->click();
        check(pages->currentIndex() == 5, "系统页导航失败");
        check(child<QTabWidget>(window, "systemTabs")->count() == 2, "非管理员不应看到用户管理标签页");
        check(window.findChild<QWidget*>("userAdminTab") == nullptr, "非管理员暴露了用户管理页");

        child<QPushButton>(window, "navLive")->click();
        window.resize(1100, 720);
        capture(window, "compact");
        start->click();
        waitFor([&] { return count->text().toInt() >= 3; }, "紧凑模式检测超时");
        window.close(); // 检测中关闭也必须收回后台线程
    }
    QThreadPool::globalInstance()->waitForDone();
    check(!QFileInfo::exists(cfg.database), "离线演示模式不应创建或写入数据库");

    // 第二段：SQLite 全链路（首次创建管理员登录 -> 实时检测落库 -> 良率看板读回真实统计）
    {
        LoginDialog login("SQLite");
        login.show();
        child<QLineEdit>(login, "account")->setText("evan");
        child<QLineEdit>(login, "password")->setText(QUuid::createUuid().toString());
        child<QCheckBox>(login, "setup")->setChecked(true);
        child<QPushButton>(login, "login")->click();
        waitFor([&] { return login.result() == QDialog::Accepted; }, "SQLite 登录验证超时");
        check(login.identity().session.has_value(), "正式登录应签发会话");
        check(login.identity().user.role == Role::Admin, "首次创建账号角色应为管理员");

        MainWindow window(login.identity());
        window.resize(1360, 840);
        window.show();
        auto* start = child<QPushButton>(window, "start");
        auto* stop = child<QPushButton>(window, "stop");
        auto* save = child<QCheckBox>(window, "save");
        waitFor([&] { return start->isEnabled() && save->isEnabled(); }, "SQLite 任务加载超时");
        save->setChecked(true);

        // 样本前 12 帧带划痕，第 13 帧起为合格件，运行至少 15 帧保证良/不良均有记录。
        start->click();
        auto* count = child<QLabel>(window, "inspected");
        waitFor([&] { return count->text().toInt() >= 15; }, "SQLite 实时检测落库超时");
        stop->click();
        waitFor([&] { return start->isEnabled() && !stop->isEnabled(); }, "SQLite 停止检测超时");
        const int inspected = count->text().toInt();
        check(inspected >= 15, "正式检测入库件数不足");

        child<QPushButton>(window, "navStats")->click();
        auto* totalLabel = child<QLabel>(window, "statsTotal");
        auto* goodLabel = child<QLabel>(window, "statsGood");
        auto* badLabel = child<QLabel>(window, "statsBad");
        auto* yieldLabel = child<QLabel>(window, "statsYield");
        auto* statsPage = child<QStackedWidget>(window, "pages")->widget(3);
        auto* statsErr = child<QLabel>(*statsPage, "error");
        const auto diag = [&] {
            return ("SQLite 看板查询超时: inspected=" + QString::number(inspected) +
                    " total=" + totalLabel->text() +
                    " err=" + statsErr->text()).toStdString();
        };
        {
            QElapsedTimer t;
            t.start();
            while (totalLabel->text().toInt() < inspected && t.elapsed() < 15000) {
                QApplication::processEvents();
                QThread::msleep(10);
            }
            if (totalLabel->text().toInt() < inspected) throw std::runtime_error(diag());
        }

        const int total = totalLabel->text().toInt();
        const int good = goodLabel->text().toInt();
        const int bad = badLabel->text().toInt();
        check(total == inspected, "看板总数与入库件数不一致");
        check(good >= 3 && (total <= 60 ? bad == 12 : bad >= 12) && good + bad == total,
              "看板良/不良拆分与样本不符");
        check(yieldLabel->text().endsWith("%"), "看板良率格式异常");

        auto* catView = child<QChartView>(window, "categoryChart");
        auto* trendView = child<QChartView>(window, "trendChart");
        check(hasSeriesType(catView, QAbstractSeries::SeriesTypePie), "真实数据看板缺少缺陷饼图");
        check(hasSeriesType(trendView, QAbstractSeries::SeriesTypeLine), "真实数据看板缺少良率折线图");
        capture(window, "sqlite-dashboard");
        child<QPushButton>(window, "barMode")->click();
        check(hasSeriesType(catView, QAbstractSeries::SeriesTypeBar), "真实数据看板切换柱状图失败");

        // 切到缺陷追溯与复核页：筛选划痕 -> 标记一条误报 -> 回看板验证良品+1、不良-1
        child<QPushButton>(window, "navDefect")->click();
        auto* defectTable = child<QTableView>(window, "defectTable");
        waitFor([&] { return defectTable->model()->rowCount() >= qMin(inspected, 20); }, "SQLite 缺陷列表加载超时");
        auto* classBox = child<QComboBox>(window, "defectClass");
        classBox->setCurrentIndex(1); // scratch
        child<QPushButton>(window, "defectQuery")->click();
        waitFor([&] { return defectTable->model()->rowCount() == bad && child<QPushButton>(window, "btnFalsePositive")->isEnabled(); },
                "SQLite 划痕筛选超时");
        capture(window, "sqlite-defects");
        child<QLineEdit>(window, "defectNote")->setText("反光误报");
        child<QPushButton>(window, "btnFalsePositive")->click();
        waitFor([&] { return defectTable->model()->rowCount() == bad - 1; }, "SQLite 标记误报后列表未刷新");

        child<QPushButton>(window, "navStats")->click();
        waitFor([&] { return goodLabel->text().toInt() == good + 1 && badLabel->text().toInt() == bad - 1; },
                "SQLite 误报剔除后看板未联动更新");

        // 产线与任务管理页：新增二号产线与任务并启动
        child<QPushButton>(window, "navTask")->click();
        auto* lineTable = child<QTableView>(window, "lineTable");
        auto* taskTable = child<QTableView>(window, "taskTable");
        waitFor([&] { return lineTable->model()->rowCount() == 1; }, "SQLite 产线列表加载超时");
        child<QPushButton>(window, "btnNewLine")->click();
        child<QLineEdit>(window, "lineCode")->setText("LOCAL-02");
        child<QLineEdit>(window, "lineName")->setText("二号精密装配线");
        child<QLineEdit>(window, "lineLocation")->setText("B车间");
        child<QPushButton>(window, "btnSaveLine")->click();
        waitFor([&] { return lineTable->model()->rowCount() == 2 && taskTable->model()->rowCount() == 0; },
                "SQLite 新建产线失败");

        child<QPushButton>(window, "btnNewTask")->click();
        child<QLineEdit>(window, "taskCode")->setText("LOCAL-T02");
        child<QLineEdit>(window, "taskName")->setText("端面外观检测");
        child<QPushButton>(window, "btnSaveTask")->click();
        waitFor([&] { return taskTable->model()->rowCount() == 1 && child<QPushButton>(window, "btnTaskRun")->isEnabled(); },
                "SQLite 新建任务失败");
        child<QPushButton>(window, "btnTaskRun")->click();
        waitFor([&] { return taskTable->model()->index(0, 5).data().toString() == "运行中"; },
                "SQLite 启动任务状态未更新");
        capture(window, "tasks");
        child<QPushButton>(window, "navLive")->click();
        auto* liveLine=child<QComboBox>(window,"liveLine");
        waitFor([&]{return liveLine->isEnabled() && liveLine->count()==2;},"实时页未刷新产线");
        liveLine->setCurrentIndex(1);
        waitFor([&]{return start->isEnabled() &&
            child<QComboBox>(window,"liveTask")->currentText()=="端面外观检测";},"实时页未刷新任务");

        // 系统与日志管理页（管理员视角：3 个标签页全开）
        child<QPushButton>(window, "navSystem")->click();
        auto* sysTabs = child<QTabWidget>(window, "systemTabs");
        check(sysTabs->count() == 3, "管理员应看到用户管理、告警与审计三个标签页");
        auto* userTable = child<QTableView>(window, "userTable");
        waitFor([&] { return userTable->model()->rowCount() == 1; }, "管理员用户列表加载超时");
        const QString inspPassword = QUuid::createUuid().toString();
        child<QPushButton>(window, "btnNewUser")->click();
        child<QLineEdit>(window, "userAccount")->setText("inspector1");
        child<QLineEdit>(window, "userDisplay")->setText("一号质检员");
        child<QComboBox>(window, "userRole")->setCurrentIndex(1); // 质检员
        child<QLineEdit>(window, "userPassword")->setText(inspPassword);
        child<QPushButton>(window, "btnSaveUser")->click();
        waitFor([&] { return userTable->model()->rowCount() == 2; }, "新建质检员失败");
        capture(window, "system-users");

        sysTabs->setCurrentIndex(1); // 告警记录
        auto* alertTable = child<QTableView>(window, "alertTable");
        waitFor([&] { return alertTable->model()->rowCount() >= 2; }, "告警记录加载超时");
        capture(window, "system-alerts");
        child<QPushButton>(window, "btnAlertAck")->click();
        waitFor([&] { return alertTable->model()->index(0, 5).data().toString() == "已处理"; },
                "标记告警已处理失败");

        sysTabs->setCurrentIndex(2); // 操作审计日志
        auto* auditTable = child<QTableView>(window, "auditTable");
        waitFor([&] { return auditTable->model()->rowCount() >= 5; }, "操作审计日志加载超时");
        capture(window, "system-audit");
        window.close();

        // 第三段：以质检员角色重新登录，验证权限隔离（隐藏用户管理，产线/任务只读）
        LoginDialog inspLogin("SQLite");
        inspLogin.show();
        child<QLineEdit>(inspLogin, "account")->setText("inspector1");
        child<QLineEdit>(inspLogin, "password")->setText(inspPassword);
        child<QPushButton>(inspLogin, "login")->click();
        waitFor([&] { return inspLogin.result() == QDialog::Accepted; }, "质检员登录超时");
        check(inspLogin.identity().user.role == Role::Inspector, "质检员角色不匹配");

        MainWindow inspWindow(inspLogin.identity());
        inspWindow.resize(1360, 840);
        inspWindow.show();
        child<QPushButton>(inspWindow, "navSystem")->click();
        check(child<QTabWidget>(inspWindow, "systemTabs")->count() == 2, "质检员不应看到用户管理页");
        check(inspWindow.findChild<QWidget*>("userAdminTab") == nullptr, "质检员暴露了用户管理控件");
        check(inspWindow.findChild<QLabel*>("auditRestricted") != nullptr, "质检员应看到审计权限提示");
        child<QPushButton>(inspWindow, "navTask")->click();
        waitFor([&] { return child<QTableView>(inspWindow, "lineTable")->model()->rowCount() == 2; },
                "质检员产线只读加载超时");
        check(!child<QPushButton>(inspWindow, "btnSaveLine")->isEnabled(), "质检员不应允许保存产线");
        inspWindow.close();
    }

    QThreadPool::globalInstance()->waitForDone();
    DBManager::instance().closeCurrentThread();
    std::cout << "Desktop UI demo and SQLite end-to-end checks passed\n";
    return 0;
} catch (const std::exception& e) {
    QThreadPool::globalInstance()->waitForDone();
    DBManager::instance().closeCurrentThread();
    std::cerr << e.what() << '\n';
    return 1;
}
