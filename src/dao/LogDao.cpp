#include "LogDao.h"
#include "DBManager.h"
#include <QJsonDocument>

void LogDao::append(QSqlDatabase db, QVariant actor, const QString& action, const QString& target,
                    QVariant targetId, bool success, const QJsonObject& detail)
{
    sql::exec(db, "INSERT INTO operation_log(user_id,action,target_type,target_id,result,detail) "
                  "VALUES(?,?,?,?,?,?)", {actor, action, target, targetId,
                  success ? "SUCCESS" : "FAILURE",
                  QString::fromUtf8(QJsonDocument(detail).toJson(QJsonDocument::Compact))});
}
