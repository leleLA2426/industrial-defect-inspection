#include "core/ModuleServices.h"
#include "core/DefectService.h"
#include "core/UserService.h"
#include "dao/DBManager.h"
#include <QCoreApplication>
#include <QTemporaryDir>
#include <QUuid>
#include <iostream>

int main(int argc, char** argv) try
{
    QCoreApplication app(argc, argv);
    QTemporaryDir dir;
    if (!dir.isValid()) return 1;
    DBConfig cfg;
    cfg.driver = "QSQLITE";
    cfg.database = dir.filePath("测试.db");
    DBManager::instance().configure(cfg);
    UserService users;
    auto secret = QUuid::createUuid().toString();
    users.bootstrapAdmin("evan", "测试管理员", secret);
    auto actor = users.login("evan", secret).value();
    auto line = TaskService().lines(actor).first();
    auto task = TaskService().tasks(actor, line.id).first();
    const auto now = QDateTime::currentDateTimeUtc().addSecs(-10);
    DefectService service;
    DefectInput data;
    data.taskId = task.id;
    data.imagePath = "测试.png";
    data.detectedAt = now;
    data.detections = {{0,"scratch",0.9f,{0,0,5,7}}, {1,"dent",0.77f,{3,4,2,8}}};
    for (int i=1; i<=5; ++i) {
        data.sampleNo = i;
        service.saveAsync(actor, data).get();
    }
    DefectFilter filter;
    filter.defectClass="dent";
    auto page = service.page(actor, filter);
    if (page.total != 5 || page.rows.first().mainClass != "scratch") return 2;
    service.review(actor, page.rows.first().id, Review::FalsePositive, "反光");
    const auto report = StatsService().summary(actor, now.addSecs(-1), now.addSecs(10), line.id);
    if (report.good!=1 || report.total!=5 || report.categories.size()!=2 ||
        report.categories.front().boxes!=4 || report.days.front().fraction!=0.2) return 3;
    const auto allLines = StatsService().summary(actor, now.addSecs(-1), now.addSecs(10), 0);
    if (allLines.good!=1 || allLines.total!=5 || allLines.categories.size()!=2) return 5;
    auto q = sql::exec(DBManager::instance().connection(), "SELECT COUNT(*) FROM alert_log");
    if (!q.next() || q.value(0).toInt()!=2) return 4;
    std::cout << "SQLite auth, tasks, save, review, alerts and stats passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
