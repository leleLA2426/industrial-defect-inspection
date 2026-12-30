#pragma once
#include "model/BusinessTypes.h"
#include <QSqlDatabase>

// 在检测事务中读取任务规则，保存告警快照。推送程序只需处理 PENDING 记录。
struct AlertRules {
    double minYield;
    qint64 window;
    qint64 consecutive;
};

class AlertDao {
public:
    static AlertRules lockRules(QSqlDatabase db, Id task, Id sample);
    static void evaluate(QSqlDatabase db, Id task, Id sample, const AlertRules& rules);
};
