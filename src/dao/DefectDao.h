#pragma once
#include "model/BusinessTypes.h"
#include <QSqlDatabase>

// DAO 不保存连接或 UI 对象。事务边界、复核权限和输入校验由 Service 决定。
class DefectDao final {
public:
    static Id insert(QSqlDatabase db, const DefectInput& input, const QString& boxes);
    static DefectPage page(QSqlDatabase db, const DefectFilter& filter, int limit, qint64 offset);
    static void review(QSqlDatabase db, Id id, Id reviewer, Review decision, const QString& note);
};
