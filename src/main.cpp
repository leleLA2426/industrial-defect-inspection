#include <QApplication>
#include "dao/DBManager.h"
#include <QLabel>
#include <QSqlDatabase>
#include <QtCharts/QChart>
#include <onnxruntime_cxx_api.h>
#include <opencv2/core.hpp>

// 输入为命令行参数。自检模式以退出码表示结果，普通模式只显示工程入口。
// 所有对象由当前栈帧管理，Qt 控件先于 QApplication 析构。此处不加载模型或连接数据库。
int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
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

    QLabel window(QStringLiteral("工业零部件缺陷检测与管理系统"));
    window.setWindowTitle(QStringLiteral("工程初始化"));
    window.setAlignment(Qt::AlignCenter);
    window.resize(480, 160);
    window.show();
    return app.exec();
}
