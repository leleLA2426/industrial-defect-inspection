#include "DBManager.h"
#include <QCoreApplication>
#include <QSqlError>
#include <QUuid>
#include <stdexcept>
#include <utility>

namespace {
struct ThreadConnection {
    QString name;
    void close()
    {
        if (name.isEmpty()) return;
        // removeDatabase 要求最后一个 QSqlDatabase 引用已析构。
        if (QSqlDatabase::contains(name)) {
            QSqlDatabase::database(name, false).close();
            QSqlDatabase::removeDatabase(name);
        }
        name.clear();
    }
    ~ThreadConnection() { if (QCoreApplication::instance()) close(); }
};
thread_local ThreadConnection current;

[[noreturn]] void fail(const char* stage, const QSqlError& error)
{
    // 不回显绑定值、数据库密码或完整 SQL。
    throw std::runtime_error(QString("%1 [%2] %3").arg(QString::fromUtf8(stage),
        error.nativeErrorCode(), error.driverText()).toStdString());
}
} // namespace

DBConfig DBConfig::fromEnvironment()
{
    DBConfig c;
    c.host = qEnvironmentVariable("INSPECTION_DB_HOST", c.host);
    c.port = qEnvironmentVariable("INSPECTION_DB_PORT", "3306").toInt();
    c.database = qEnvironmentVariable("INSPECTION_DB_NAME", c.database);
    c.username = qEnvironmentVariable("INSPECTION_DB_USER");
    c.password = qEnvironmentVariable("INSPECTION_DB_PASSWORD");
    return c;
}

DBManager& DBManager::instance()
{
    static DBManager manager;
    return manager;
}

void DBManager::configure(DBConfig config)
{
    std::lock_guard<std::mutex> lock(mutex_);
    if (configured_) throw std::logic_error("数据库已初始化");
    if (config.host.trimmed().isEmpty() || config.database.isEmpty() ||
        config.username.isEmpty() || config.port < 1 || config.port > 65535)
        throw std::invalid_argument("数据库配置缺失或端口无效");
    config_ = std::move(config);
    configured_ = true;
}

QSqlDatabase DBManager::connection()
{
    if (!current.name.isEmpty()) {
        auto db = QSqlDatabase::database(current.name, false);
        if (db.isOpen()) return db;
    }
    current.close();
    DBConfig config;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!configured_) throw std::logic_error("请先配置数据库");
        config = config_;
    }
    if (!QSqlDatabase::isDriverAvailable("QMYSQL"))
        throw std::runtime_error("缺少 Qt QMYSQL 驱动或其客户端依赖");
    current.name = "inspection_" + QUuid::createUuid().toString(QUuid::WithoutBraces);
    try {
        auto db = QSqlDatabase::addDatabase("QMYSQL", current.name);
        db.setHostName(config.host);
        db.setPort(config.port);
        db.setDatabaseName(config.database);
        db.setConnectOptions("MYSQL_OPT_CONNECT_TIMEOUT=5;MYSQL_OPT_READ_TIMEOUT=15;MYSQL_OPT_WRITE_TIMEOUT=15");
        if (!db.open(config.username, config.password)) fail("数据库连接失败", db.lastError());
        sql::exec(db, "SET time_zone = '+00:00'");
        sql::exec(db, "SET NAMES utf8mb4");
        return db;
    } catch (...) {
        current.close();
        throw;
    }
}

void DBManager::closeCurrentThread() { current.close(); }

QSqlQuery sql::exec(QSqlDatabase db, const QString& statement, const QVariantList& args)
{
    QSqlQuery q(db);
    if (!q.prepare(statement)) fail("预编译失败", q.lastError());
    for (const auto& arg : args) q.addBindValue(arg);
    if (!q.exec()) fail("执行数据库语句失败", q.lastError());
    return q;
}

QString sql::utc(const QDateTime& time)
{
    if (!time.isValid()) throw std::invalid_argument("时间无效");
    return time.toUTC().toString("yyyy-MM-dd HH:mm:ss.zzz");
}

sql::Transaction::Transaction(QSqlDatabase db) : db_(std::move(db))
{
    if (!db_.transaction()) fail("开启事务失败", db_.lastError());
}

sql::Transaction::~Transaction()
{
    if (active_ && !db_.rollback()) db_.close();
}

void sql::Transaction::commit()
{
    if (!active_) throw std::logic_error("事务已经结束");
    if (!db_.commit()) fail("提交失败", db_.lastError());
    active_ = false;
}
