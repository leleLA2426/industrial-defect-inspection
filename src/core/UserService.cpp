#include "UserService.h"
#include "Password.h"
#include "dao/DBManager.h"
#include "dao/LogDao.h"
#include "dao/UserDao.h"
#include "dao/ModuleSql.h"
#include <QCryptographicHash>
#include <stdexcept>

namespace {
void normalize(UserFields& fields)
{
    fields.username = fields.username.trimmed();
    fields.displayName = fields.displayName.trimmed();
    if (fields.username.isEmpty() || fields.username.size() > 64 ||
        fields.displayName.isEmpty() || fields.displayName.size() > 80)
        throw std::invalid_argument("用户名或显示名为空或超长");
}

// 会话只携带凭据版本摘要。密码重置后旧会话无法继续授权。
QByteArray tag(const QString& encoded)
{
    return QCryptographicHash::hash(encoded.toLatin1(), QCryptographicHash::Sha256);
}

bool authorized(QSqlDatabase db, Id id, const QByteArray& version, Permission permission)
{
    const auto user = UserDao::byId(db, id);
    return user && user->active && version == tag(user->hash) && UserService::allows(user->role, permission);
}
} // namespace

bool UserService::allows(Role role, Permission permission)
{
    switch (role) {
    case Role::Admin: return true;
    case Role::Inspector:
        return permission == Permission::Read || permission == Permission::Record ||
               permission == Permission::Review;
    case Role::Supervisor:
        return permission == Permission::Read || permission == Permission::ManageTasks;
    }
    return false;
}

bool UserService::can(const Session& actor, Permission permission) const
{
    return authorized(DBManager::instance().connection(), actor.id(), actor.credentialTag_, permission);
}

void UserService::require(QSqlDatabase db, const Session& actor, Permission permission)
{
    if (!authorized(db, actor.id(), actor.credentialTag_, permission))
        throw std::runtime_error("权限不足或登录凭据已失效");
}

Id UserService::bootstrapAdmin(QString username, QString displayName, const QString& password)
{
    UserFields fields{username, displayName, Role::Admin, true};
    normalize(fields);
    const auto hash = Password::encode(password);
    auto db = DBManager::instance().connection();
    sql::Transaction tx(db);
    if (UserDao::hasAdmin(db)) throw std::logic_error("管理员已初始化");
    const Id id = UserDao::insert(db, fields, hash);
    if (db.driverName() == "QSQLITE") {
        // 首次本地配置创建一条明确标记的示例线，正式 MySQL 仍使用既有任务。
        const auto line = sql::exec(db, moduleSql::AddLine,
            {"LOCAL-01","本地示例产线","本地",id,"RUNNING"}).lastInsertId();
        const auto task = sql::exec(db, moduleSql::AddTask,
            {"LOCAL-T01","轴承外观检测",line,"models/inspection_sample.onnx",0.5,0.45,0.95,5,3,id}).lastInsertId();
        sql::exec(db, moduleSql::TaskStatus, {"RUNNING",task,"DRAFT"});
    }
    LogDao::append(db, id, "BOOTSTRAP_ADMIN", "sys_user", id);
    tx.commit();
    return id;
}

std::optional<Session> UserService::login(const QString& username, const QString& password)
{
    auto db = DBManager::instance().connection();
    sql::Transaction tx(db);
    const auto user = UserDao::byUsername(db, username.trimmed());
    const bool matched = Password::verify(password, user ? user->hash : QString());
    const bool ok = user && user->active && matched;
    const QVariant id = user ? QVariant(user->id) : QVariant();
    // 失败也提交审计，不记录输入的账号文本、密码、盐或派生密钥。
    LogDao::append(db, id, "LOGIN", "sys_user", id, ok);
    tx.commit();
    if (!ok) return std::nullopt;
    return Session(user->id, tag(user->hash));
}

UserInfo UserService::profile(const Session& actor)
{
    auto db = DBManager::instance().connection();
    sql::Transaction tx(db);
    require(db, actor, Permission::Read);
    auto user = UserDao::get(db, actor.id());
    tx.commit();
    return user;
}

Id UserService::create(const Session& actor, UserFields fields, const QString& password)
{
    normalize(fields);
    const auto hash = Password::encode(password);
    auto db = DBManager::instance().connection();
    sql::Transaction tx(db);
    require(db, actor, Permission::ManageUsers);
    const Id id = UserDao::insert(db, fields, hash);
    LogDao::append(db, actor.id(), "CREATE_USER", "sys_user", id);
    tx.commit();
    return id;
}

UserInfo UserService::get(const Session& actor, Id id)
{
    auto db = DBManager::instance().connection();
    sql::Transaction tx(db);
    require(db, actor, Permission::ManageUsers);
    auto user = UserDao::get(db, id);
    tx.commit();
    return user;
}

QVector<UserInfo> UserService::list(const Session& actor, int page, int pageSize)
{
    if (page < 1 || pageSize < 1 || pageSize > 200) throw std::invalid_argument("分页范围无效");
    auto db = DBManager::instance().connection();
    sql::Transaction tx(db);
    require(db, actor, Permission::ManageUsers);
    auto rows = UserDao::list(db, pageSize, qint64(page - 1) * pageSize);
    tx.commit();
    return rows;
}

void UserService::update(const Session& actor, Id id, UserFields fields)
{
    normalize(fields);
    if (actor.id() == id && (!fields.enabled || fields.role != Role::Admin))
        throw std::logic_error("不能停用当前管理员或降低自身权限");
    auto db = DBManager::instance().connection();
    sql::Transaction tx(db);
    require(db, actor, Permission::ManageUsers);
    UserDao::update(db, id, fields);
    LogDao::append(db, actor.id(), "UPDATE_USER", "sys_user", id);
    tx.commit();
}

void UserService::resetPassword(const Session& actor, Id id, const QString& newPassword)
{
    const auto hash = Password::encode(newPassword);
    auto db = DBManager::instance().connection();
    sql::Transaction tx(db);
    require(db, actor, Permission::ManageUsers);
    UserDao::reset(db, id, hash);
    LogDao::append(db, actor.id(), "RESET_PASSWORD", "sys_user", id);
    tx.commit();
}

void UserService::remove(const Session& actor, Id id)
{
    if (actor.id() == id) throw std::logic_error("不能删除当前管理员");
    auto db = DBManager::instance().connection();
    sql::Transaction tx(db);
    require(db, actor, Permission::ManageUsers);
    UserDao::remove(db, id);
    LogDao::append(db, actor.id(), "DELETE_USER", "sys_user", id);
    tx.commit();
}
