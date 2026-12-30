#pragma once
#include "model/BusinessTypes.h"
#include <QJsonObject>

// 本阶段提供接口契约和对应 SQL。后续实现须在事务内检查权限并绑定参数。
// 具体 SQL 见 dao/ModuleSql.h、dao/AlertDao.cpp、dao/LogDao.cpp。
struct LineConfig {
    Id id = 0, supervisorId = 0;
    QString code, name, location, status;
};
struct Thresholds {
    double confidence = 0.5, nms = 0.45, minYield = 0.95;
    int window = 100, consecutive = 3;
};
struct TaskConfig {
    Id id = 0, lineId = 0;
    QString code, name, modelPath, status;
    Thresholds thresholds;
};

class TaskService {
public:
    QVector<LineConfig> lines(const Session&);
    Id addLine(const Session&, const LineConfig&);
    void editLine(const Session&, const LineConfig&);
    QVector<TaskConfig> tasks(const Session&, Id line);
    Id addTask(const Session&, const TaskConfig&);
    void editDraft(const Session&, const TaskConfig&);
    void changeStatus(const Session&, Id task, QString before, QString after);
    // 事务顺序为 LockThresholds、SetThresholds、LogDao::append(UPDATE_THRESHOLDS)。
    void setThresholds(const Session&, Id task, const Thresholds&);
};

struct CategoryShare { QString label; qint64 boxes; double fraction; };
struct DailyYield { QDate dayUtc; qint64 total, good; double fraction; };
struct Dashboard {
    qint64 total = 0, good = 0;
    QVector<CategoryShare> categories;
    QVector<DailyYield> days;
};
class StatsService {
public:
    Dashboard summary(const Session&, QDateTime from, QDateTime until);
};

struct AlertMessage { Id id, taskId, sampleNo; QString type, channel, message; };
class AlertService {
public:
    // 触发及入库已接入 DefectService。这里只声明后续推送接口。
    QVector<AlertMessage> pending(const Session&, int limit);
    void markSent(const Session&, Id alert);
    void markFailed(const Session&, Id alert, QString reason);
};

struct AuditEntry {
    Id id, userId, targetId;
    QString action, targetType, result;
    QJsonObject detail;
    QDateTime operatedAt;
};
class LogService {
public:
    // 审计写入由业务事务调用 LogDao，管理员只能通过本入口读取。
    QVector<AuditEntry> page(const Session&, QDateTime from, QDateTime until, int page, int pageSize);
};
