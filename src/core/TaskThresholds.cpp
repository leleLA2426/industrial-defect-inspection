#include "ModuleServices.h"
#include "UserService.h"
#include "dao/DBManager.h"
#include "dao/TaskDao.h"
#include "dao/LogDao.h"
#include <stdexcept>

namespace {
QJsonObject snapshot(const Thresholds& t)
{
    return {{"confidence", t.confidence}, {"nms", t.nms}, {"yield", t.minYield},
            {"window", t.window}, {"consecutive", t.consecutive}};
}
} // namespace

// 只记录数据库实际落盘的五位小数阈值，不把未经舍入的输入当成变更结果。
void TaskService::setThresholds(const Session& actor, Id task, const Thresholds& values)
{
    const auto valid = [](double n){ return n >= 0 && n <= 1; };
    if (!valid(values.confidence) || !valid(values.nms) || !valid(values.minYield) ||
        values.window < 1 || values.consecutive < 1)
        throw std::invalid_argument("任务阈值超出范围");
    auto db = DBManager::instance().connection();
    sql::Transaction tx(db);
    UserService::require(db, actor, Permission::ManageTasks);
    const auto before = snapshot(TaskDao::lockThresholds(db, task));
    TaskDao::setThresholds(db, task, values);
    const auto after = snapshot(TaskDao::lockThresholds(db, task));
    if (before != after)
        LogDao::append(db, actor.id(), "UPDATE_THRESHOLDS", "detection_task", task, true,
                       {{"before", before}, {"after", after}});
    tx.commit();
}
