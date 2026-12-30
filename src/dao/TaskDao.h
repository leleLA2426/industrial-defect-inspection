#pragma once
#include "model/BusinessTypes.h"
#include <QSqlDatabase>

class TaskDao {
public:
    // 仅在现有事务中调用，读取后保留任务行锁直至事务结束。
    static Thresholds lockThresholds(QSqlDatabase db, Id task);
    static void setThresholds(QSqlDatabase db, Id task, const Thresholds& values);
};
