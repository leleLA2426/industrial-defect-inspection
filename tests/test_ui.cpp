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
        window.close();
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
