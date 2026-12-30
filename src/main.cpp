#include <QApplication>
#include "dao/DBManager.h"
#include "ui/LoginDialog.h"
#include "ui/MainWindow.h"
#include <QThreadPool>
#include <QSqlDatabase>
#include <QtCharts/QChart>
#include <onnxruntime_cxx_api.h>
#include <opencv2/core.hpp>

// 配置只初始化一次。注销销毁页面和检测线程，再进入新的登录会话。
int main(int argc, char *argv[])
{
    QApplication::setAttribute(Qt::AA_EnableHighDpiScaling);
    QApplication::setAttribute(Qt::AA_UseHighDpiPixmaps);
    QApplication app(argc, argv);
    app.setApplicationName("DefectInspection");
    if (app.arguments().contains(QStringLiteral("--check-dependencies"))) {
        // 实际调用各库，避免只检查到头文件却遗漏动态链接或 SQL 驱动问题。
        QtCharts::QChart chart;
        chart.setTitle(QStringLiteral("Qt Charts"));
        const auto &api = Ort::GetApi();
        if (chart.title().isEmpty() || cv::getVersionMajor() != 4 || !api.CreateEnv)
            return 1;
        const auto driver = app.arguments().contains("--sqlite") ?
            QString("QSQLITE") : DBConfig::fromEnvironment().driver;
        if (!QSqlDatabase::isDriverAvailable(driver)) {
            qCritical("SQL driver not found");
            return 2;
        }
        QSqlDatabase db = QSqlDatabase::addDatabase(driver);
        return db.isValid() ? 0 : 3;
    }

    ui::applyStyle(app);
    const auto cfg=app.arguments().contains("--sqlite") ? DBConfig::localFile() : DBConfig::fromEnvironment();
    QString error;
    try { DBManager::instance().configure(cfg); }
    catch (const std::exception& e) { error=QString::fromUtf8(e.what())+"，可加 --sqlite 启动"; }
    for (;;) {
        LoginDialog login(cfg.driver=="QSQLITE" ? "SQLite" : "MySQL",error);
        if (login.exec()!=QDialog::Accepted) break;
        MainWindow window(login.identity());
        window.show();
        app.exec();
        if (!window.logoutRequested()) break;
    }
    QThreadPool::globalInstance()->waitForDone();
    return 0;
}
