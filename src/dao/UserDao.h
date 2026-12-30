#pragma once
#include "model/BusinessTypes.h"
#include <QSqlDatabase>
#include <optional>

// 含口令哈希的内部行只用于认证和授权，不返回给 UI。
struct AuthRow {
    Id id;
    QString hash;
    Role role;
    bool active;
};

class UserDao {
public:
    static bool hasAdmin(QSqlDatabase db);
    static std::optional<AuthRow> byUsername(QSqlDatabase db, const QString& name);
    static std::optional<AuthRow> byId(QSqlDatabase db, Id id);
    static Id insert(QSqlDatabase db, const UserFields& fields, const QString& hash);
    static UserInfo get(QSqlDatabase db, Id id);
    static QVector<UserInfo> list(QSqlDatabase db, int limit, qint64 offset);
    static void update(QSqlDatabase db, Id id, const UserFields& fields);
    static void reset(QSqlDatabase db, Id id, const QString& hash);
    static void remove(QSqlDatabase db, Id id);
};
