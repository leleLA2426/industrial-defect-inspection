#include "core/UserService.h"
#include "core/ModuleServices.h"
#include "core/DefectService.h"
#include "dao/DBManager.h"
#include "dao/ModuleSql.h"
#include <QCoreApplication>
#include <QUuid>
#include <iostream>
#include <stdexcept>

namespace {
void check(bool ok, const char* reason)
{
    if (!ok) throw std::runtime_error(reason);
}

template<class F> void rejected(F operation)
{
    try { operation(); }
    catch (const std::exception&) { return; }
    throw std::runtime_error("非法操作未被拒绝");
}

int scalar(QSqlDatabase db, const QString& statement, const QVariantList& args = {})
{
    auto q = sql::exec(db, statement, args);
    check(q.next(), "没有查询结果");
    return q.value(0).toInt();
}
} // namespace

// 必须使用新建、已导入 seed.sql 的隔离库。测试会创建用户、复核记录及告警。
int main(int argc, char** argv) try
{
    QCoreApplication app(argc, argv);
    if (qEnvironmentVariable("INSPECTION_TEST_FIXTURES") != "1") return 77;
    auto& manager = DBManager::instance();
    manager.configure(DBConfig::fromEnvironment());
    {
        auto db = manager.connection();
        check(manager.connection().connectionName() == db.connectionName(), "同线程未复用连接");
        check(scalar(db, "SELECT COUNT(*) FROM sys_user") == 4, "请使用一次性测试库");
        check(scalar(db, "SELECT COUNT(*) FROM defect_record") == 5, "测试集不匹配");
        // 待接入 Service 的 SQL 也经由真实 QMYSQL 参数绑定执行，测试结束整体回滚。
        {
            sql::Transaction tx(db);
            auto line = sql::exec(db, moduleSql::AddLine, {"IT", "测试线", "A", 3, "IDLE"}).lastInsertId();
            sql::exec(db, moduleSql::EditLine, {"测试线 B", "B", 3, "RUNNING", line});
            auto lines = sql::exec(db, moduleSql::Lines);
            check(lines.next(), "产线查询失败");
            lines.finish();
            auto task = sql::exec(db, moduleSql::AddTask, {"IT-01", "测试", line, "models/x.onnx",
                0.5, 0.4, 0.95, 10, 3, 1}).lastInsertId();
            sql::exec(db, moduleSql::EditDraft, {"测试 2", line, "models/y.onnx", task});
            sql::exec(db, moduleSql::TaskStatus, {"RUNNING", task, "DRAFT"});
            auto tasks = sql::exec(db, moduleSql::Tasks, {line});
            check(tasks.next() && tasks.value(9).toString() == "RUNNING", "任务绑定或状态错误");
            tasks.finish();
            check(scalar(db, moduleSql::Pending, {10}) == 2, "告警队列查询失败");
            check(sql::exec(db, moduleSql::MarkSent, {2}).numRowsAffected() == 1, "告警状态更新失败");
            check(sql::exec(db, moduleSql::MarkFailed, {"稍后重试", 2}).numRowsAffected() == 0,
                  "已推送告警被重复更新");
            check(scalar(db, moduleSql::AuditPage, {"2026-01-01", "2026-02-01", 5, 0}) == 2,
                  "审计分页错误");
        }
        check(scalar(db, "SELECT COUNT(*) FROM production_line") == 2, "事务未回滚");
        const QString password = QUuid::createUuid().toString();
        UserService users;
        const auto rootId = users.bootstrapAdmin("test_admin", "测试管理员", password);
        rejected([&]{ users.bootstrapAdmin("second", "管理员", password); });
        check(!users.login("test_admin", "wrong") && !users.login("demo_admin", password) &&
              !users.login("test_admin' OR 'x'='x", password), "错误认证通过");
        const auto admin = users.login("test_admin", password).value();
        check(users.profile(admin).role == Role::Admin, "登录角色未读取");
        check(TaskService().lines(admin).size() == 2 && TaskService().tasks(admin,1).size() == 1,
              "实时检测页产线任务读取失败");
        check(TaskService().nextSample(admin,1) == 6, "采集序号错误");
        check(admin.id() == rootId, "管理员身份错误");
        const auto uid = users.create(admin, {"tester", "质检'员", Role::Inspector, true}, password);
        const auto inspector = users.login("tester", password).value();
        check(users.get(admin, uid).displayName == "质检'员", "账号查询失败");
        check(users.list(admin, 1, 10).size() == 5, "逻辑删除用户未过滤");
        rejected([&]{ users.remove(inspector, rootId); });
        rejected([&]{ users.remove(admin, rootId); });
        users.update(admin, uid, {"tester", "二号质检员", Role::Inspector, false});
        check(!users.login("tester", password) && !users.can(inspector, Permission::Review),
              "禁用用户仍可操作");
        users.update(admin, uid, {"tester", "二号质检员", Role::Inspector, true});
        const QString changed = QUuid::createUuid().toString();
        users.resetPassword(admin, uid, changed);
        check(!users.can(inspector, Permission::Review), "密码重置后旧会话仍可用");
        check(!users.login("tester", password), "原密码未失效");
        const auto reviewer = users.login("tester", changed).value();
        TaskService tasks;
        Thresholds updated;
        updated.confidence = 0.71;
        rejected([&]{ tasks.setThresholds(reviewer, 2, updated); });
        tasks.setThresholds(admin, 2, updated);
        check(scalar(db, "SELECT COUNT(*) FROM detection_task WHERE id=2 AND confidence_threshold=0.71") == 1 &&
              scalar(db, "SELECT COUNT(*) FROM operation_log WHERE action='UPDATE_THRESHOLDS' "
                         "AND target_id=2 AND JSON_EXTRACT(detail,'$.before.confidence')=0.6") == 1,
              "阈值更新或变更审计失败");
        const Id newLine = tasks.addLine(admin, {0, rootId, "L-IT-03", "三号测试线", "C区", "IDLE"});
        rejected([&]{ tasks.editLine(reviewer, {newLine, rootId, "L-IT-03", "越权修改", "C", "RUNNING"}); });
        tasks.editLine(admin, {newLine, rootId, "L-IT-03", "三号测试线(运行)", "C区", "RUNNING"});
        const Id newTask = tasks.addTask(admin, {0, newLine, "T-IT-03", "三号线初检", "models/t.onnx", "DRAFT", {}});
        tasks.editDraft(admin, {newTask, newLine, "T-IT-03", "三号线外观检测", "models/t2.onnx", "DRAFT", {}});
        tasks.changeStatus(admin, newTask, "DRAFT", "RUNNING");
        tasks.changeStatus(admin, newTask, "RUNNING", "FINISHED");
        rejected([&]{ tasks.editDraft(admin, {newTask, newLine, "T-IT-03", "结束后不可改", "models/t3.onnx", "FINISHED", {}}); });
        AlertService alerts;
        check(alerts.pending(admin, 10).size() == 1 && alerts.pending(admin, 10).front().id == 2 &&
              alerts.list(admin).size() == 2, "AlertService 查询失败");
        rejected([&]{ alerts.markSent(reviewer, 2); });
        alerts.markSent(admin, 2);
        check(alerts.pending(admin, 10).isEmpty() && alerts.list(admin, "SENT").size() == 2,
              "AlertService 状态更新失败");
        LogService logs;
        const auto auditNow = QDateTime::currentDateTimeUtc();
        rejected([&]{ logs.page(reviewer, auditNow.addDays(-1), auditNow.addDays(1), 1, 20); });
        check(!logs.page(admin, auditNow.addDays(-1), auditNow.addDays(1), 1, 20).isEmpty(), "LogService 审计分页失败");

        const auto from = QDateTime::fromString("2026-01-12T00:00:00Z", Qt::ISODate);
        const auto to = from.addDays(1);
        const QVariantList range{sql::utc(from), sql::utc(to), 0, 0};
        const auto report = StatsService().summary(admin, from, to, 1);
        check(report.total == 5 && report.good == 2 && report.categories.size() == 3 &&
              report.days.size() == 1 && report.days.front().fraction == 0.4 &&
              StatsService().summary(admin, from, to, 2).total == 0, "按线统计或日期查询错误");
        check(scalar(db, moduleSql::Totals, range) == 5, "逐件统计错误");
        auto categories = sql::exec(db, moduleSql::Categories, range);
        check(categories.next() && categories.value(0).toString() == "scratch" &&
              categories.value(1).toInt() == 2, "次要缺陷统计失败");
        categories.finish();
        {
            DefectService defects(8);
            DefectFilter filter;
            filter.from = from;
            filter.until = to;
            filter.lineId = 1;
            filter.defectClass = "scratch";
            auto page = defects.page(reviewer, filter, 1, 1);
            check(page.total == 2 && page.rows.size() == 1 && page.rows.front().id == 4,
                  "次要类别过滤或第一页错误");
            check(defects.page(reviewer, filter, 2, 1).rows.front().id == 3, "分页排序错误");
            filter.defectClass = "scratch' OR 1=1";
            check(defects.page(reviewer, filter).total == 0, "类别未参数化");
            filter.defectClass.clear();
            filter.lineId = 2;
            check(defects.page(reviewer, filter).total == 0, "产线过滤错误");
            filter.lineId = 1;
            filter.until = from.addSecs(301);
            check(defects.page(reviewer, filter).total == 0, "时间上限未排除");
            defects.review(reviewer, 4, Review::FalsePositive, "误检'反光");
            filter.until = to;
            check(defects.page(reviewer, filter).total == 4, "未剔除误报");
            filter.includeFalsePositives = true;
            check(defects.page(reviewer, filter).total == 5, "无法追溯原始误报");
            rejected([&]{ defects.review(reviewer, 4, Review::Confirm, "重复"); });
            defects.review(reviewer, 5, Review::Confirm, "确认裂纹");
            auto daily = sql::exec(db, moduleSql::Daily, range);
            check(daily.next() && daily.value(1).toInt() == 5 && daily.value(2).toInt() == 3,
                  "复核后良品统计错误");
            daily.finish();
            DefectInput input;
            input.taskId = 1;
            input.sampleNo = 6;
            input.imagePath = "data/测试'图.png";
            input.detectedAt = to.addMSecs(123);
            input.inferenceMs = 12.345;
            input.detections = {{0,"scratch",0.65f,{1,2,3,4}}, {1,"dent",0.94f,{2,3,4,5}}};
            tasks.changeStatus(admin,1,"RUNNING","PAUSED");
            rejected([&]{ defects.saveAsync(reviewer,input).get(); });
            tasks.changeStatus(admin,1,"PAUSED","RUNNING");
            auto first = defects.saveAsync(reviewer, input);
            auto duplicate = defects.saveAsync(reviewer, input);
            const auto id = first.get();
            rejected([&]{ duplicate.get(); });
            check(scalar(db, "SELECT COUNT(*) FROM alert_log WHERE sample_no=6 AND alert_type='LOW_YIELD'") == 1,
                  "低良率告警未写入");
            filter.from = to;
            filter.until = to.addSecs(1);
            page = defects.page(reviewer, filter);
            check(page.total == 1 && page.rows[0].id == id && page.rows[0].mainClass == "dent" &&
                  page.rows[0].detectedAt == input.detectedAt && page.rows[0].boxes.size() == 2,
                  "时间精度、主缺陷排序或 JSON 错误");
            input.detections.clear();
            input.sampleNo = 7;
            defects.saveAsync(reviewer, input).get();
            input.detections = {{1,"dent",0.94f,{2,3,4,5}}};
            for (int i = 8; i <= 10; ++i) {
                input.sampleNo = i;
                defects.saveAsync(reviewer, input).get();
            }
            check(scalar(db, "SELECT COUNT(*) FROM alert_log WHERE sample_no=10 AND alert_type='CONSECUTIVE_DEFECT'") == 1,
                  "连续缺陷未触发告警");
            input.sampleNo = 11;
            input.detections[0].box.width = 0;
            rejected([&]{ defects.saveAsync(reviewer, input).get(); });
            check(scalar(db, "SELECT COUNT(*) FROM defect_record WHERE sample_no=11") == 0, "非法框被写入");
        }
        check(QSqlDatabase::connectionNames().size() == 1, "异步线程连接未释放");
        std::future<Id> pending;
        {
            DefectService writer;
            DefectInput last;
            last.taskId = 1;
            last.sampleNo = 12;
            last.imagePath = "data/last.png";
            last.detectedAt = to.addSecs(1);
            pending = writer.saveAsync(reviewer, last);
        }
        check(pending.get() > 0, "析构未排空写入队列");
        users.remove(admin, uid);
        check(!users.can(reviewer, Permission::Review) && !users.login("tester", changed),
              "逻辑删除未生效");
        rejected([&]{ users.get(admin, uid); });
        check(scalar(db, "SELECT COUNT(*) FROM operation_log WHERE action='DELETE_USER' AND target_id=?", {uid}) == 1,
              "缺少删除审计");
        check(scalar(db, "SELECT COUNT(*) FROM operation_log WHERE action='LOGIN' AND result='FAILURE'") >= 3,
              "缺少失败登录审计");
    }
    manager.closeCurrentThread();
    check(QSqlDatabase::connectionNames().isEmpty(), "主线程连接未释放");
    std::cout << "MySQL service integration checks passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
