#include "AlertDao.h"
#include "DBManager.h"
#include <cmath>
#include <stdexcept>

AlertRules AlertDao::lockRules(QSqlDatabase db, Id task, Id sample)
{
    // 同一任务串行写入，允许相机丢帧造成的序号空缺，拒绝重复或迟到的旧样本。
    // 写入和状态切换共用任务行锁。每帧在事务内重查，避免旧页面持有过期状态。
    auto q = sql::exec(db, "SELECT t.yield_threshold,t.yield_window,t.consecutive_limit,t.status,l.status "
                           "FROM detection_task t JOIN production_line l ON l.id=t.line_id "
                           "WHERE t.id=? FOR UPDATE", {task});
    if (!q.next()) throw std::invalid_argument("检测任务不存在");
    if (q.value(3).toString()!="RUNNING" || q.value(4).toString()!="RUNNING")
        throw std::logic_error("产线或任务已停止运行，当前帧未入库");
    AlertRules result{q.value(0).toDouble(), q.value(1).toLongLong(), q.value(2).toLongLong()};
    q.finish();
    auto latest = sql::exec(db, "SELECT sample_no FROM defect_record WHERE task_id=? "
                                "ORDER BY sample_no DESC LIMIT 1 FOR UPDATE", {task});
    if (latest.next() && sample <= latest.value(0).toULongLong())
        throw std::logic_error("同一任务的样本序号必须递增");
    return result;
}

void AlertDao::evaluate(QSqlDatabase db, Id task, Id sample, const AlertRules& rules)
{
    // 按最近实际检测的 N 件计算原判良率。先舍入到告警表精度，避免写入后违反 CHECK。
    auto window = sql::exec(db, "SELECT COUNT(*),SUM(1-is_defective) FROM "
        "(SELECT is_defective FROM defect_record WHERE task_id=? ORDER BY sample_no DESC LIMIT ?) AS recent",
        {task, rules.window});
    if (!window.next()) throw std::runtime_error("无法读取良率窗口");
    const qint64 count = window.value(0).toLongLong();
    const double good = window.value(1).toDouble();
    window.finish();
    if (count == rules.window) {
        const double yield = std::round(good * 100000.0 / double(count)) / 100000.0;
        if (yield < rules.minYield)
            sql::exec(db, "INSERT INTO alert_log(task_id,sample_no,alert_type,observed_value,"
                          "threshold_value,message) VALUES(?,?,'LOW_YIELD',?,?,?)",
                      {task, sample, yield, rules.minYield, "检测窗口良率低于阈值"});
    }

    // 只在连续不合格数首次达到 K 时记录一次。第 K+1 件用于判断该连续段是否已告警。
    auto tail = sql::exec(db, "SELECT is_defective FROM defect_record WHERE task_id=? "
                              "ORDER BY sample_no DESC LIMIT ?", {task, rules.consecutive + 1});
    qint64 streak = 0;
    while (tail.next() && tail.value(0).toInt() == 1) ++streak;
    tail.finish();
    if (streak == rules.consecutive)
        sql::exec(db, "INSERT INTO alert_log(task_id,sample_no,alert_type,observed_value,"
                      "threshold_value,message) VALUES(?,?,'CONSECUTIVE_DEFECT',?,?,?)",
                  {task, sample, streak, rules.consecutive, "连续不合格件数达到阈值"});
}
