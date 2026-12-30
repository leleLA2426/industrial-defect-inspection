#include "DefectDao.h"
#include "DBManager.h"
#include <QJsonDocument>
#include <stdexcept>

namespace {
// 以字符串读取 DATETIME(3)，避免驱动将无时区字段解释为桌面所在地时间。
QDateTime timestamp(const QVariant& v)
{
    if (v.isNull()) return {};
    return QDateTime::fromString(v.toString().replace(' ', 'T') + 'Z', Qt::ISODateWithMs);
}
} // namespace

Id DefectDao::insert(QSqlDatabase db, const DefectInput& input, const QString& boxes)
{
    if (db.driverName() == "QSQLITE") {
        const auto& items = input.detections;
        const bool ng = !items.empty();
        auto q = sql::exec(db, "INSERT INTO defect_record(task_id,sample_no,image_path,bbox_json,"
            "inference_ms,detected_at,review_status,is_defective,defect_class,confidence) "
            "VALUES(?,?,?,?,?,?,?,?,?,?)", {input.taskId,input.sampleNo,input.imagePath,boxes,
            input.inferenceMs,sql::utc(input.detectedAt),ng ? "PENDING" : "NOT_REQUIRED",int(ng),
            ng ? QVariant(QString::fromStdString(items.front().className)) : QVariant(),
            ng ? QVariant(double(items.front().confidence)) : QVariant()});
        const auto record = q.lastInsertId().toULongLong();
        for (size_t i=0; i<items.size(); ++i)
            sql::exec(db,"INSERT INTO defect_box(record_id,position,label) VALUES(?,?,?)",
                      {record,int(i),QString::fromStdString(items[i].className)});
        return record;
    }
    const auto q = sql::exec(db, "INSERT INTO defect_record "
        "(task_id,sample_no,image_path,bbox_json,inference_ms,detected_at,review_status) "
        "VALUES(?,?,?,?,?,?,?)", {input.taskId, input.sampleNo, input.imagePath, boxes,
        input.inferenceMs, sql::utc(input.detectedAt),
        input.detections.empty() ? "NOT_REQUIRED" : "PENDING"});
    return q.lastInsertId().toULongLong();
}

DefectPage DefectDao::page(QSqlDatabase db, const DefectFilter& filter, int limit, qint64 offset)
{
    QString where = " FROM defect_record r JOIN detection_task t ON t.id=r.task_id WHERE 1=1";
    QVariantList params;
    // 仅拼接固定 SQL 片段，所有用户输入、页长和偏移量都用绑定参数传入。
    if (filter.from.isValid()) {
        where += " AND r.detected_at>=?";
        params << sql::utc(filter.from);
    }
    if (filter.until.isValid()) {
        where += " AND r.detected_at<?";
        params << sql::utc(filter.until);
    }
    if (filter.lineId) {
        where += " AND t.line_id=?";
        params << filter.lineId;
    }
    if (!filter.defectClass.isEmpty()) {
        where += db.driverName()=="QSQLITE"
            ? " AND EXISTS(SELECT 1 FROM defect_box b WHERE b.record_id=r.id AND b.label=?)"
            : " AND JSON_CONTAINS(r.bbox_json,JSON_OBJECT('label',CAST(? AS CHAR CHARACTER SET utf8mb4)))";
        params << filter.defectClass;
    }
    if (!filter.includeFalsePositives) where += " AND r.review_status<>'FALSE_POSITIVE'";
    DefectPage result;
    auto count = sql::exec(db, "SELECT COUNT(*)" + where, params);
    if (!count.next()) throw std::runtime_error("无法读取检测记录总数");
    result.total = count.value(0).toLongLong();
    count.finish();
    params << limit << offset;
    auto q = sql::exec(db, "SELECT r.id,r.task_id,r.sample_no,t.line_id,r.image_path,r.defect_class,"
        "r.confidence,CAST(r.bbox_json AS CHAR CHARACTER SET utf8mb4),r.inference_ms,"
        "CAST(r.detected_at AS CHAR),r.review_status,r.reviewer_id,CAST(r.reviewed_at AS CHAR),"
        "r.review_note" + where + " ORDER BY r.detected_at DESC,r.id DESC LIMIT ? OFFSET ?", params);
    while (q.next()) {
        DefectRecord r;
        r.id = q.value(0).toULongLong();
        r.taskId = q.value(1).toULongLong();
        r.sampleNo = q.value(2).toULongLong();
        r.lineId = q.value(3).toULongLong();
        r.imagePath = q.value(4).toString();
        r.mainClass = q.value(5).toString();
        r.confidence = q.value(6).toDouble();
        const auto json = QJsonDocument::fromJson(q.value(7).toString().toUtf8());
        if (!json.isArray()) throw std::runtime_error("数据库中的检测框格式无效");
        r.boxes = json.array();
        r.inferenceMs = q.value(8).toDouble();
        r.detectedAt = timestamp(q.value(9));
        r.reviewStatus = q.value(10).toString();
        r.reviewerId = q.value(11).toULongLong();
        r.reviewedAt = timestamp(q.value(12));
        r.reviewNote = q.value(13).toString();
        result.rows.push_back(std::move(r));
    }
    return result;
}

void DefectDao::review(QSqlDatabase db, Id id, Id reviewer, Review decision, const QString& note)
{
    QString status;
    switch (decision) {
    case Review::Confirm: status = "CONFIRMED"; break;
    case Review::FalsePositive: status = "FALSE_POSITIVE"; break;
    case Review::Missed: status = "MISSED"; break;
    default: throw std::invalid_argument("复核结论无效");
    }
    // 用原状态作为更新条件。两名质检员同时提交时，仅第一笔可以修改记录。
    const auto q = sql::exec(db, "UPDATE defect_record SET review_status=?,reviewer_id=?,"
        "reviewed_at=UTC_TIMESTAMP(3),review_note=? WHERE id=? AND "
        "review_status IN ('PENDING','NOT_REQUIRED') AND is_defective=?",
        {status, reviewer, note, id, int(decision != Review::Missed)});
    if (q.numRowsAffected() != 1)
        throw std::logic_error("记录不存在、已复核或结论与模型原判冲突");
}
