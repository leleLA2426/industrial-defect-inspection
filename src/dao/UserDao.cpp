#include "UserDao.h"
#include "DBManager.h"
#include <stdexcept>

namespace {
QString roleName(Role role)
{
    switch (role) {
    case Role::Admin: return "ADMIN";
    case Role::Inspector: return "INSPECTOR";
    case Role::Supervisor: return "SUPERVISOR";
    }
    throw std::invalid_argument("无效角色");
}

Role parseRole(const QString& name)
{
    if (name == "ADMIN") return Role::Admin;
    if (name == "INSPECTOR") return Role::Inspector;
    if (name == "SUPERVISOR") return Role::Supervisor;
    throw std::runtime_error("数据库角色无效");
}

std::optional<AuthRow> auth(QSqlQuery q)
{
    if (!q.next()) return std::nullopt;
    return AuthRow{q.value(0).toULongLong(), q.value(1).toString(), parseRole(q.value(2).toString()),
                   q.value(3).toInt() == 1 && q.value(4).toInt() == 0};
}

UserInfo info(const QSqlQuery& q)
{
    UserInfo result;
    result.id = q.value(0).toULongLong();
    result.username = q.value(1).toString();
    result.displayName = q.value(2).toString();
    result.role = parseRole(q.value(3).toString());
    result.enabled = q.value(4).toInt() == 1;
    return result;
}
} // namespace

bool UserDao::hasAdmin(QSqlDatabase db)
{
    // 在初始化事务内锁定管理员记录，禁止在删除、禁用后再次开放初始化。
    auto q = sql::exec(db, "SELECT id FROM sys_user WHERE role='ADMIN' "
                           "AND password_hash IS NOT NULL FOR UPDATE");
    return q.next();
}

std::optional<AuthRow> UserDao::byUsername(QSqlDatabase db, const QString& name)
{
    return auth(sql::exec(db, "SELECT id,password_hash,role,is_enabled,is_deleted "
                              "FROM sys_user WHERE username=? FOR SHARE", {name}));
}

std::optional<AuthRow> UserDao::byId(QSqlDatabase db, Id id)
{
    return auth(sql::exec(db, "SELECT id,password_hash,role,is_enabled,is_deleted "
                              "FROM sys_user WHERE id=? FOR SHARE", {id}));
}

Id UserDao::insert(QSqlDatabase db, const UserFields& f, const QString& hash)
{
    auto q = sql::exec(db, "INSERT INTO sys_user(username,display_name,role,is_enabled,password_hash) "
                           "VALUES(?,?,?,?,?)", {f.username, f.displayName, roleName(f.role), int(f.enabled), hash});
    return q.lastInsertId().toULongLong();
}

UserInfo UserDao::get(QSqlDatabase db, Id id)
{
    auto q = sql::exec(db, "SELECT id,username,display_name,role,is_enabled FROM sys_user "
                           "WHERE id=? AND is_deleted=0", {id});
    if (!q.next()) throw std::runtime_error("用户不存在");
    return info(q);
}

QVector<UserInfo> UserDao::list(QSqlDatabase db, int limit, qint64 offset)
{
    auto q = sql::exec(db, "SELECT id,username,display_name,role,is_enabled FROM sys_user "
                           "WHERE is_deleted=0 ORDER BY id LIMIT ? OFFSET ?", {limit, offset});
    QVector<UserInfo> rows;
    while (q.next()) rows.push_back(info(q));
    return rows;
}

void UserDao::update(QSqlDatabase db, Id id, const UserFields& f)
{
    // 相同值更新也可能返回影响行数 0，先锁定目标以判别记录是否存在。
    auto target = sql::exec(db, "SELECT id FROM sys_user WHERE id=? AND is_deleted=0 FOR UPDATE", {id});
    if (!target.next()) throw std::runtime_error("用户不存在");
    target.finish();
    sql::exec(db, "UPDATE sys_user SET username=?,display_name=?,role=?,is_enabled=? WHERE id=?",
              {f.username, f.displayName, roleName(f.role), int(f.enabled), id});
}

void UserDao::reset(QSqlDatabase db, Id id, const QString& hash)
{
    if (sql::exec(db, "UPDATE sys_user SET password_hash=? WHERE id=? AND is_deleted=0",
                  {hash, id}).numRowsAffected() != 1) throw std::runtime_error("用户不存在");
}

void UserDao::remove(QSqlDatabase db, Id id)
{
    if (sql::exec(db, "UPDATE sys_user SET is_enabled=0,is_deleted=1 WHERE id=? AND is_deleted=0",
                  {id}).numRowsAffected() != 1) throw std::runtime_error("用户不存在或已经删除");
}
