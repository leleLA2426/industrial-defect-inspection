#include "MonitorDao.h"
#include "DBManager.h"
#include "ModuleSql.h"
#include <stdexcept>

QVector<LineConfig> MonitorDao::lines(QSqlDatabase db)
{
    auto q = sql::exec(db, moduleSql::Lines);
    QVector<LineConfig> rows;
    while (q.next())
        rows.append({q.value(0).toULongLong(), q.value(4).toULongLong(), q.value(1).toString(),
                     q.value(2).toString(), q.value(3).toString(), q.value(5).toString()});
    return rows;
}

QVector<TaskConfig> MonitorDao::tasks(QSqlDatabase db, Id line)
{
    auto q = sql::exec(db, moduleSql::Tasks, {line});
    QVector<TaskConfig> rows;
    while (q.next()) {
        Thresholds values{q.value(4).toDouble(), q.value(5).toDouble(), q.value(6).toDouble(),
                          q.value(7).toInt(), q.value(8).toInt()};
        rows.append({q.value(0).toULongLong(), line, q.value(1).toString(), q.value(2).toString(),
                     q.value(3).toString(), q.value(9).toString(), values});
    }
    return rows;
}

Id MonitorDao::nextSample(QSqlDatabase db, Id task)
{
    auto q = sql::exec(db, "SELECT COALESCE(MAX(sample_no),0)+1 FROM defect_record WHERE task_id=?", {task});
    if (!q.next()) throw std::runtime_error("获取采集序号失败");
    return q.value(0).toULongLong();
}

// 同一快照内读取三组统计。按件计算良率，按框计算类型分布。
Dashboard MonitorDao::summary(QSqlDatabase db, const QDateTime& from, const QDateTime& until, Id line)
{
    const QVariantList args{sql::utc(from), sql::utc(until), line, line};
    Dashboard data;
    auto totals = sql::exec(db, moduleSql::Totals, args);
    if (!totals.next()) throw std::runtime_error("读取统计总数失败");
    data.total = totals.value(0).toLongLong();
    data.good = totals.value(1).toLongLong();
    totals.finish();
    const auto typesSql = db.driverName() == "QSQLITE" ?
        "SELECT b.label,COUNT(*) AS boxes FROM defect_box b JOIN defect_record r ON r.id=b.record_id "
        "JOIN detection_task t ON t.id=r.task_id WHERE r.detected_at>=? AND r.detected_at<? "
        "AND r.review_status<>'FALSE_POSITIVE' AND (?=0 OR t.line_id=?) GROUP BY b.label ORDER BY boxes DESC,b.label"
        : moduleSql::Categories;
    auto types = sql::exec(db, typesSql, args);
    qint64 boxes = 0;
    while (types.next()) {
        const auto count = types.value(1).toLongLong();
        data.categories.append({types.value(0).toString(), count, 0.0});
        boxes += count;
    }
    for (auto& type : data.categories) type.fraction = double(type.boxes) / double(boxes);
    types.finish();
    auto days = sql::exec(db, moduleSql::Daily, args);
    while (days.next())
        data.days.append({days.value(0).toDate(), days.value(1).toLongLong(),
                          days.value(2).toLongLong(), days.value(3).toDouble()});
    return data;
}
