#pragma once
#include <QSqlDatabase>
#include <QVariant>
#include <QJsonObject>

// 审计与业务写入共用调用方事务。未识别的登录用户以 SQL NULL 表示。
class LogDao {
public:
    static void append(QSqlDatabase db, QVariant actor, const QString& action, const QString& target,
                       QVariant targetId, bool success = true, const QJsonObject& detail = {});
};
