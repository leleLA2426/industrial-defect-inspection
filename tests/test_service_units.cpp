#include "core/Password.h"
#include "core/UserService.h"
#include "dao/DBManager.h"
#include <QCoreApplication>
#include <iostream>
#include <stdexcept>

int main(int argc, char** argv) try
{
    QCoreApplication app(argc, argv);
    if (!Password::verify("检验", "pbkdf2-sha256$600000$000102030405060708090a0b0c0d0e0f$"
        "a9934f957dc1c0d2a0bf30c8733549c000f7d1048f5306e55d9a16e48b7f3bc4"))
        throw std::runtime_error("跨平台 PBKDF2 校验失败");
    const QString secret = QStringLiteral("测试口令' 123456");
    const auto a = Password::encode(secret);
    const auto b = Password::encode(secret);
    if (a == b || !a.startsWith("pbkdf2-sha256$600000$") || a.contains(secret))
        throw std::runtime_error("未使用独立随机盐和 SHA-256 派生");
    if (!Password::verify(secret, a) || Password::verify("wrong", a) ||
        Password::verify(secret, a + "xyz") || Password::verify(secret, {}))
        throw std::runtime_error("口令校验或错误格式处理失败");
    if (!UserService::allows(Role::Admin, Permission::ManageUsers) ||
        !UserService::allows(Role::Inspector, Permission::Review) ||
        UserService::allows(Role::Supervisor, Permission::Review) ||
        UserService::allows(Role::Inspector, Permission::ManageUsers) ||
        !UserService::allows(Role::Supervisor, Permission::ManageTasks))
        throw std::runtime_error("角色权限矩阵错误");
    // 内存库只用于单连接测试，桌面端使用多线程可共享的文件库。
    if (QSqlDatabase::isDriverAvailable("QSQLITE")) {
        {
            auto db = QSqlDatabase::addDatabase("QSQLITE", "unit");
            db.setDatabaseName(":memory:");
            if (!db.open()) throw std::runtime_error("无法打开内存库");
            sql::exec(db, "CREATE TABLE audit (note TEXT)");
            const QString payload = "零件'A";
            {
                sql::Transaction tx(db);
                sql::exec(db, "INSERT INTO audit VALUES (?)", {payload});
            }
            sql::Transaction tx(db);
            sql::exec(db, "INSERT INTO audit VALUES (?)", {payload});
            tx.commit();
            auto q = sql::exec(db, "SELECT note FROM audit");
            if (!q.next() || q.value(0).toString() != payload || q.next())
                throw std::runtime_error("参数绑定或回滚失败");
        }
        QSqlDatabase::removeDatabase("unit");
    }
    std::cout << "Service unit checks passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
