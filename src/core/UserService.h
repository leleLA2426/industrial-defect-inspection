#pragma once
#include "model/BusinessTypes.h"
#include <QSqlDatabase>
#include <optional>

// 同步业务入口，调用方应将登录和密码派生放到后台工作线程。
class UserService final {
public:
    Id bootstrapAdmin(QString username, QString displayName, const QString& password);
    std::optional<Session> login(const QString& username, const QString& password);
    UserInfo profile(const Session& actor);
    Id create(const Session& actor, UserFields fields, const QString& password);
    UserInfo get(const Session& actor, Id id);
    QVector<UserInfo> list(const Session& actor, int page = 1, int pageSize = 50);
    void update(const Session& actor, Id id, UserFields fields);
    void resetPassword(const Session& actor, Id id, const QString& newPassword);
    void remove(const Session& actor, Id id);
    bool can(const Session& actor, Permission permission) const;
    static bool allows(Role role, Permission permission);
    // 其他业务在同一事务内授权并持有共享行锁，避免账号权限在操作中途变化。
    static void require(QSqlDatabase db, const Session& actor, Permission permission);
};
