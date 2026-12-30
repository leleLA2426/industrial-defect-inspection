#include "ModuleServices.h"
#include "UserService.h"
#include "dao/DBManager.h"
#include "dao/LogDao.h"
#include "dao/ModuleSql.h"
#include "dao/MonitorDao.h"
#include <QJsonDocument>
#include <QSet>
#include <stdexcept>

namespace {
// 权限复查和数据读取共享事务，在后台调用线程中获取其专属连接。
template<class F> auto read(const Session& actor, Permission permission, F query)
{
    auto db = DBManager::instance().connection();
    sql::Transaction tx(db);
    UserService::require(db, actor, permission);
    auto data = query(db);
    tx.commit();
    return data;
}

QDateTime parseUtc(const QVariant& value)
{
    if (value.isNull()) return {};
    const QString text = value.toString().trimmed();
    if (text.isEmpty()) return {};
    return QDateTime::fromString(QString(text).replace(' ', 'T') + 'Z', Qt::ISODateWithMs);
}

void checkLineStatus(const QString& status)
{
    static const QSet<QString> allowed{"IDLE", "RUNNING", "MAINTENANCE", "DISABLED"};
    if (!allowed.contains(status)) throw std::invalid_argument("产线状态无效");
}

void checkThresholds(const Thresholds& v)
{
    const auto unit = [](double n) { return n >= 0.0 && n <= 1.0; };
    if (!unit(v.confidence) || !unit(v.nms) || !unit(v.minYield) || v.window < 1 || v.consecutive < 1)
        throw std::invalid_argument("任务阈值超出合法范围");
}

bool validTransition(const QString& before, const QString& after)
{
    if (before == "DRAFT") return after == "RUNNING" || after == "FINISHED";
    if (before == "RUNNING") return after == "PAUSED" || after == "FINISHED";
    if (before == "PAUSED") return after == "RUNNING" || after == "FINISHED";
    return false;
}
} // namespace

QVector<LineConfig> TaskService::lines(const Session& actor)
{
    return read(actor, Permission::Read, MonitorDao::lines);
}

Id TaskService::addLine(const Session& actor, const LineConfig& input)
{
    const QString code = input.code.trimmed();
    const QString name = input.name.trimmed();
    const QString location = input.location.trimmed();
    const QString status = input.status.trimmed().isEmpty() ? QStringLiteral("IDLE") : input.status.trimmed();
    if (code.isEmpty() || code.size() > 40 || name.isEmpty() || name.size() > 100 || location.size() > 160)
        throw std::invalid_argument("产线编码、名称或位置为空或超长");
    checkLineStatus(status);

    auto db = DBManager::instance().connection();
    sql::Transaction tx(db);
    UserService::require(db, actor, Permission::ManageTasks);
    const QVariant supervisor = input.supervisorId ? QVariant(input.supervisorId) : QVariant();
    const QVariant loc = location.isEmpty() ? QVariant() : QVariant(location);
    const Id id = sql::exec(db, moduleSql::AddLine, {code, name, loc, supervisor, status})
                      .lastInsertId().toULongLong();
    LogDao::append(db, actor.id(), "CREATE_LINE", "production_line", id, true,
                   {{"code", code}, {"status", status}});
    tx.commit();
    return id;
}

void TaskService::editLine(const Session& actor, const LineConfig& input)
{
    const QString name = input.name.trimmed();
    const QString location = input.location.trimmed();
    const QString status = input.status.trimmed();
    if (input.id == 0 || name.isEmpty() || name.size() > 100 || location.size() > 160)
        throw std::invalid_argument("产线标识、名称或位置无效");
    checkLineStatus(status);

    auto db = DBManager::instance().connection();
    sql::Transaction tx(db);
    UserService::require(db, actor, Permission::ManageTasks);
    auto exists = sql::exec(db, "SELECT id FROM production_line WHERE id=? FOR UPDATE", {input.id});
    if (!exists.next()) throw std::logic_error("产线不存在");
    exists.finish();
    const QVariant supervisor = input.supervisorId ? QVariant(input.supervisorId) : QVariant();
    const QVariant loc = location.isEmpty() ? QVariant() : QVariant(location);
    sql::exec(db, moduleSql::EditLine, {name, loc, supervisor, status, input.id});
    LogDao::append(db, actor.id(), "UPDATE_LINE", "production_line", input.id, true,
                   {{"name", name}, {"status", status}});
    tx.commit();
}

QVector<TaskConfig> TaskService::tasks(const Session& actor, Id line)
{
    return read(actor, Permission::Read, [line](auto db) { return MonitorDao::tasks(db, line); });
}

Id TaskService::nextSample(const Session& actor, Id task)
{
    return read(actor, Permission::Record, [task](auto db) { return MonitorDao::nextSample(db, task); });
}

Id TaskService::addTask(const Session& actor, const TaskConfig& input)
{
    const QString code = input.code.trimmed();
    const QString name = input.name.trimmed();
    const QString model = input.modelPath.trimmed();
    if (code.isEmpty() || code.size() > 64 || name.isEmpty() || name.size() > 120 ||
        input.lineId == 0 || model.isEmpty() || model.size() > 512)
        throw std::invalid_argument("任务编码、名称、产线或模型路径无效");
    checkThresholds(input.thresholds);

    auto db = DBManager::instance().connection();
    sql::Transaction tx(db);
    UserService::require(db, actor, Permission::ManageTasks);
    const auto& t = input.thresholds;
    const Id id = sql::exec(db, moduleSql::AddTask,
        {code, name, input.lineId, model, t.confidence, t.nms, t.minYield,
         t.window, t.consecutive, actor.id()}).lastInsertId().toULongLong();
    LogDao::append(db, actor.id(), "CREATE_TASK", "detection_task", id, true,
                   {{"code", code}, {"line_id", qint64(input.lineId)}});
    tx.commit();
    return id;
}

void TaskService::editDraft(const Session& actor, const TaskConfig& input)
{
    const QString name = input.name.trimmed();
    const QString model = input.modelPath.trimmed();
    if (input.id == 0 || name.isEmpty() || name.size() > 120 ||
        input.lineId == 0 || model.isEmpty() || model.size() > 512)
        throw std::invalid_argument("草稿任务参数无效");

    auto db = DBManager::instance().connection();
    sql::Transaction tx(db);
    UserService::require(db, actor, Permission::ManageTasks);
    auto current = sql::exec(db, "SELECT status FROM detection_task WHERE id=? FOR UPDATE", {input.id});
    if (!current.next()) throw std::logic_error("检测任务不存在");
    if (current.value(0).toString() != "DRAFT")
        throw std::logic_error("仅草稿状态的任务允许修改模型路径和所属产线");
    current.finish();
    sql::exec(db, moduleSql::EditDraft, {name, input.lineId, model, input.id});
    LogDao::append(db, actor.id(), "UPDATE_TASK", "detection_task", input.id, true,
                   {{"name", name}, {"line_id", qint64(input.lineId)}});
    tx.commit();
}

void TaskService::changeStatus(const Session& actor, Id task, QString before, QString after)
{
    before = before.trimmed();
    after = after.trimmed();
    if (task == 0 || !validTransition(before, after))
        throw std::invalid_argument("不允许的任务状态迁移");

    auto db = DBManager::instance().connection();
    sql::Transaction tx(db);
    UserService::require(db, actor, Permission::ManageTasks);
    const auto q = sql::exec(db, moduleSql::TaskStatus, {after, task, before});
    if (q.numRowsAffected() != 1) throw std::logic_error("任务不存在或当前状态已变更");
    LogDao::append(db, actor.id(), "CHANGE_TASK_STATUS", "detection_task", task, true,
                   {{"before", before}, {"after", after}});
    tx.commit();
}

Dashboard StatsService::summary(const Session& actor, QDateTime from, QDateTime until, Id line)
{
    if (!from.isValid() || !until.isValid() || from >= until) throw std::invalid_argument("日期区间无效");
    return read(actor, Permission::Read, [&](auto db) { return MonitorDao::summary(db, from, until, line); });
}

QVector<AlertMessage> AlertService::pending(const Session& actor, int limit)
{
    if (limit < 1 || limit > 500) throw std::invalid_argument("告警查询数量无效");
    return read(actor, Permission::Read, [limit](auto db) {
        auto q = sql::exec(db, moduleSql::Pending, {limit});
        QVector<AlertMessage> rows;
        while (q.next()) {
            rows.append({q.value(0).toULongLong(), q.value(1).toULongLong(), q.value(2).toULongLong(),
                         q.value(3).toString(), q.value(4).toString(), q.value(5).toString()});
        }
        return rows;
    });
}

QVector<AlertRecord> AlertService::list(const Session& actor, QString status, int limit)
{
    status = status.trimmed();
    if (!status.isEmpty() && status != "PENDING" && status != "SENT" && status != "FAILED")
        throw std::invalid_argument("告警状态筛选值无效");
    if (limit < 1 || limit > 500) throw std::invalid_argument("告警查询数量无效");
    return read(actor, Permission::Read, [status, limit](auto db) {
        auto q = status.isEmpty()
            ? sql::exec(db, moduleSql::AlertList, {limit})
            : sql::exec(db, moduleSql::AlertListByStatus, {status, limit});
        QVector<AlertRecord> rows;
        while (q.next()) {
            AlertRecord r;
            r.id = q.value(0).toULongLong();
            r.taskId = q.value(1).toULongLong();
            r.sampleNo = q.value(2).toULongLong();
            r.type = q.value(3).toString();
            r.observed = q.value(4).toDouble();
            r.threshold = q.value(5).toDouble();
            r.message = q.value(6).toString();
            r.channel = q.value(7).toString();
            r.status = q.value(8).toString();
            r.triggeredAt = parseUtc(q.value(9));
            r.sentAt = parseUtc(q.value(10));
            r.errorMessage = q.value(11).toString();
            rows.append(std::move(r));
        }
        return rows;
    });
}

void AlertService::markSent(const Session& actor, Id alert)
{
    if (alert == 0) throw std::invalid_argument("告警标识无效");
    auto db = DBManager::instance().connection();
    sql::Transaction tx(db);
    UserService::require(db, actor, Permission::ManageTasks);
    if (sql::exec(db, moduleSql::MarkSent, {alert}).numRowsAffected() != 1)
        throw std::logic_error("告警不存在或非待推送状态");
    LogDao::append(db, actor.id(), "ACK_ALERT", "alert_log", alert, true, {{"status", "SENT"}});
    tx.commit();
}

void AlertService::markFailed(const Session& actor, Id alert, QString reason)
{
    reason = reason.trimmed();
    if (alert == 0 || reason.isEmpty() || reason.size() > 500)
        throw std::invalid_argument("告警失败原因无效");
    auto db = DBManager::instance().connection();
    sql::Transaction tx(db);
    UserService::require(db, actor, Permission::ManageTasks);
    if (sql::exec(db, moduleSql::MarkFailed, {reason, alert}).numRowsAffected() != 1)
        throw std::logic_error("告警不存在或非待推送状态");
    LogDao::append(db, actor.id(), "FAIL_ALERT", "alert_log", alert, true, {{"status", "FAILED"}});
    tx.commit();
}

QVector<AuditEntry> LogService::page(const Session& actor, QDateTime from, QDateTime until,
                                     int page, int pageSize)
{
    if (!from.isValid() || !until.isValid() || from >= until ||
        page < 1 || pageSize < 1 || pageSize > 200)
        throw std::invalid_argument("审计查询时间区间或分页参数无效");
    return read(actor, Permission::ViewAudit, [&](auto db) {
        auto q = sql::exec(db, moduleSql::AuditPage,
                           {sql::utc(from), sql::utc(until), pageSize, qint64(page - 1) * pageSize});
        QVector<AuditEntry> rows;
        while (q.next()) {
            AuditEntry e;
            e.id = q.value(0).toULongLong();
            e.userId = q.value(1).toULongLong();
            e.action = q.value(2).toString();
            e.targetType = q.value(3).toString();
            e.targetId = q.value(4).toULongLong();
            e.result = q.value(5).toString();
            const QByteArray raw = q.value(6).type() == QVariant::ByteArray
                ? q.value(6).toByteArray() : q.value(6).toString().toUtf8();
            const auto doc = QJsonDocument::fromJson(raw);
            if (doc.isObject()) e.detail = doc.object();
            e.operatedAt = parseUtc(q.value(7));
            rows.append(std::move(e));
        }
        return rows;
    });
}
