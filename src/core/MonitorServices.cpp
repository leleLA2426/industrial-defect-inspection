#include "ModuleServices.h"
#include "UserService.h"
#include "dao/DBManager.h"
#include "dao/MonitorDao.h"
#include <stdexcept>

namespace {
// 权限复查和数据读取共享事务，在后台调用线程中获取其专属连接。
template<class F> auto read(const Session& actor, Permission permission, F query)
{
    auto db = DBManager::instance().connection();
    sql::Transaction tx(db);
    UserService::require(db, actor, permission);
    auto data = query(db);
    tx.commit();
    return data;
}
}

QVector<LineConfig> TaskService::lines(const Session& actor)
{
    return read(actor, Permission::Read, MonitorDao::lines);
}
QVector<TaskConfig> TaskService::tasks(const Session& actor, Id line)
{
    return read(actor, Permission::Read, [line](auto db){ return MonitorDao::tasks(db, line); });
}
Id TaskService::nextSample(const Session& actor, Id task)
{
    return read(actor, Permission::Record, [task](auto db){ return MonitorDao::nextSample(db, task); });
}
Dashboard StatsService::summary(const Session& actor, QDateTime from, QDateTime until, Id line)
{
    if (!from.isValid() || !until.isValid() || from >= until) throw std::invalid_argument("日期区间无效");
    return read(actor, Permission::Read, [&](auto db){ return MonitorDao::summary(db, from, until, line); });
}
