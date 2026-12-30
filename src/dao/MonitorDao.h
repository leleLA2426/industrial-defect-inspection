#pragma once
#include "core/ModuleServices.h"
#include <QSqlDatabase>

// 主界面只通过业务层取得值对象，查询和数据库句柄不跨线程。
namespace MonitorDao {
QVector<LineConfig> lines(QSqlDatabase);
QVector<TaskConfig> tasks(QSqlDatabase, Id line);
Id nextSample(QSqlDatabase, Id task);
Dashboard summary(QSqlDatabase, const QDateTime& from, const QDateTime& until, Id line);
}
