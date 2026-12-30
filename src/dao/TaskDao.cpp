#include "TaskDao.h"
#include "DBManager.h"
#include "ModuleSql.h"
#include <stdexcept>

Thresholds TaskDao::lockThresholds(QSqlDatabase db, Id task)
{
    auto q = sql::exec(db, moduleSql::LockThresholds, {task});
    if (!q.next()) throw std::logic_error("任务不存在或已经结束");
    return {q.value(0).toDouble(), q.value(1).toDouble(), q.value(2).toDouble(),
            q.value(3).toInt(), q.value(4).toInt()};
}

void TaskDao::setThresholds(QSqlDatabase db, Id task, const Thresholds& v)
{
    sql::exec(db, moduleSql::SetThresholds, {v.confidence, v.nms, v.minYield, v.window,
                                            v.consecutive, task});
}
