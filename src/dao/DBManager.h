#pragma once
#include <QDateTime>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QVariant>
#include <mutex>

struct DBConfig {
#ifdef INSPECTION_SQLITE
    QString driver = "QSQLITE";
#else
    QString driver = "QMYSQL";
#endif
    QString host = "127.0.0.1";
    int port = 3306;
    QString database = "industrial_inspection";
    QString username;
    QString password;
    static DBConfig fromEnvironment();
    static DBConfig localFile();
};

// 单例只共享不可变的连接配置。每个线程按需创建自己的命名连接，不跨线程传递句柄。
class DBManager final {
public:
    static DBManager& instance();
    void configure(DBConfig config); // 程序启动时调用一次
    QSqlDatabase connection();       // 返回值只在调用线程有效
    void closeCurrentThread();       // 所有查询及句柄离开作用域后调用
    DBManager(const DBManager&) = delete;
    DBManager& operator=(const DBManager&) = delete;
private:
    DBManager() = default;
    std::mutex mutex_;
    DBConfig config_;
    bool configured_ = false;
};

namespace sql {
// 调用方只提供固定 SQL 和独立参数列表。失败抛异常，禁止拼接外部输入。
QSqlQuery exec(QSqlDatabase db, const QString& statement, const QVariantList& args = {});
QString utc(const QDateTime& time);

// 同一连接上的原子操作。未显式提交时由析构函数回滚，禁止复制事务对象。
class Transaction final {
public:
    explicit Transaction(QSqlDatabase db);
    ~Transaction();
    Transaction(const Transaction&) = delete;
    Transaction& operator=(const Transaction&) = delete;
    void commit();
private:
    QSqlDatabase db_;
    bool active_ = true;
};
} // namespace sql
