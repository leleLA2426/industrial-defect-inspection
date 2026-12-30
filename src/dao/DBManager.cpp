#include "DBManager.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <QSqlError>
#include <QUuid>
#include <limits>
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

DBConfig DBConfig::localFile()
{
    DBConfig c;
    c.driver = "QSQLITE";
    c.database = qEnvironmentVariable("INSPECTION_SQLITE_PATH",
        QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + "/inspection.sqlite");
    return c;
}

DBConfig DBConfig::fromEnvironment()
{
    DBConfig c;
    c.driver = qEnvironmentVariable("INSPECTION_DB_DRIVER", c.driver).toUpper();
    if (c.driver == "QSQLITE") return localFile();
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
    if (config.driver == "QSQLITE") {
        if (config.database.isEmpty() || config.database == ":memory:" ||
            !QDir().mkpath(QFileInfo(config.database).absolutePath()))
            throw std::invalid_argument("请指定可写的 SQLite 文件");
        config.database = QFileInfo(config.database).absoluteFilePath();
        Q_INIT_RESOURCE(schema_sqlite);
    } else if (config.driver != "QMYSQL" || config.host.trimmed().isEmpty() ||
               config.database.isEmpty() || config.username.isEmpty() || config.port < 1 || config.port > 65535)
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
    if (!QSqlDatabase::isDriverAvailable(config.driver))
        throw std::runtime_error(("缺少 Qt 数据库驱动或依赖 " + config.driver).toStdString());
    current.name = "inspection_" + QUuid::createUuid().toString(QUuid::WithoutBraces);
    try {
        auto db = QSqlDatabase::addDatabase(config.driver, current.name);
        if (config.driver == "QSQLITE") {
            db.setDatabaseName(config.database);
            db.setConnectOptions("QSQLITE_BUSY_TIMEOUT=5000");
            if (!db.open()) fail("打开 SQLite 失败", db.lastError());
            sql::exec(db, "PRAGMA foreign_keys=ON");
            sql::exec(db, "PRAGMA journal_mode=WAL");
            auto version = sql::exec(db, "PRAGMA user_version");
            if (!version.next()) throw std::runtime_error("读取 SQLite 版本失败");
            const int schema = version.value(0).toInt();
            version.finish();
            if (schema == 0) {
                QFile script(":/sql/sqlite.sql");
                if (!script.open(QIODevice::ReadOnly)) throw std::runtime_error("缺少本地建表脚本");
                sql::Transaction tx(db);
                const auto statements = QString::fromUtf8(script.readAll()).split(';', QString::SkipEmptyParts);
                for (const auto& s : statements)
                    if (!s.trimmed().isEmpty()) sql::exec(db, s);
                sql::exec(db, "PRAGMA user_version=1");
                tx.commit();
            } else if (schema != 1) throw std::runtime_error("SQLite 库版本不受支持");
            return db;
        }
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
    QString command = statement;
    if (db.driverName() == "QSQLITE") {
        // SQLite 由文件事务负责并发控制，没有 MySQL 的行锁语法。
        command.remove(" FOR UPDATE").remove(" FOR SHARE");
        command.replace("UTC_TIMESTAMP(3)", "strftime('%Y-%m-%d %H:%M:%f','now')");
        command.replace("CAST(r.bbox_json AS CHAR CHARACTER SET utf8mb4)", "r.bbox_json");
    }
    if (!q.prepare(command)) fail("预编译失败", q.lastError());
    const bool sqlite = db.driverName() == "QSQLITE";
    for (const auto& arg : args) {
        // Qt 5.12 的 QSQLITE 未处理 ULongLong，会退化为文本绑定，导致 ?=0 等无列亲和比较恒假。
        if (sqlite && arg.type() == QVariant::ULongLong) {
            const quint64 v = arg.toULongLong();
            if (v > static_cast<quint64>(std::numeric_limits<qint64>::max()))
                throw std::overflow_error("SQLite 整数参数超出 64 位有符号范围");
            q.addBindValue(static_cast<qint64>(v));
        } else {
            q.addBindValue(arg);
        }
    }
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
