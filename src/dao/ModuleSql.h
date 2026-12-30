#pragma once

// 后续 Task / Stats / Alert / Log DAO 使用 sql::exec(db, 语句, 参数列表)。
// 所有 ? 按出现顺序绑定，时间边界传 sql::utc()，报表使用 UTC 日历日。
namespace moduleSql {
// 产线和任务查询均包括历史数据。停用产线、结束任务替代级联删除。
inline constexpr auto Lines =
    "SELECT id,line_code,line_name,location,supervisor_id,status FROM production_line ORDER BY id";
inline constexpr auto AddLine =
    "INSERT INTO production_line(line_code,line_name,location,supervisor_id,status) VALUES(?,?,?,?,?)";
inline constexpr auto EditLine =
    "UPDATE production_line SET line_name=?,location=?,supervisor_id=?,status=? WHERE id=?";
inline constexpr auto Tasks =
    "SELECT id,task_code,task_name,model_path,confidence_threshold,nms_threshold,yield_threshold,"
    "yield_window,consecutive_limit,status FROM detection_task WHERE line_id=? ORDER BY id";
inline constexpr auto AddTask =
    "INSERT INTO detection_task(task_code,task_name,line_id,model_path,confidence_threshold,"
    "nms_threshold,yield_threshold,yield_window,consecutive_limit,created_by) VALUES(?,?,?,?,?,?,?,?,?,?)";
inline constexpr auto EditDraft =
    "UPDATE detection_task SET task_name=?,line_id=?,model_path=? WHERE id=? AND status='DRAFT'";
inline constexpr auto TaskStatus =
    "UPDATE detection_task SET status=? WHERE id=? AND status=?";
inline constexpr auto LockThresholds =
    "SELECT confidence_threshold,nms_threshold,yield_threshold,yield_window,consecutive_limit "
    "FROM detection_task WHERE id=? AND status<>'FINISHED' FOR UPDATE";
inline constexpr auto SetThresholds =
    "UPDATE detection_task SET confidence_threshold=?,nms_threshold=?,yield_threshold=?,"
    "yield_window=?,consecutive_limit=? WHERE id=? AND status<>'FINISHED'";

// 复核后的良品包括原判合格且未标记漏检的样本，以及明确判为误报的样本。
inline constexpr auto Totals = R"SQL(
    SELECT COUNT(*) AS total,
           COALESCE(SUM(review_status='FALSE_POSITIVE' OR
                   (is_defective=0 AND review_status<>'MISSED')),0) AS good
    FROM defect_record WHERE detected_at>=? AND detected_at<?
    AND (?=0 OR task_id IN (SELECT id FROM detection_task WHERE line_id=?))
)SQL";
inline constexpr auto Daily = R"SQL(
    SELECT day_utc, COUNT(*) AS total, SUM(good) AS passed, AVG(good) AS yield_rate
    FROM (SELECT DATE(detected_at) AS day_utc,
           (review_status='FALSE_POSITIVE' OR (is_defective=0 AND review_status<>'MISSED')) AS good
          FROM defect_record WHERE detected_at>=? AND detected_at<?
          AND (?=0 OR task_id IN (SELECT id FROM detection_task WHERE line_id=?))) AS parts
    GROUP BY day_utc ORDER BY day_utc
)SQL";
// 类别占比按有效框数计算，多缺陷件拆框。漏检没有预测框，不猜测类别。
inline constexpr auto Categories = R"SQL(
    SELECT j.label, COUNT(*) AS boxes, COUNT(*) / SUM(COUNT(*)) OVER () AS share
    FROM defect_record r
    JOIN JSON_TABLE(r.bbox_json, '$[*]' COLUMNS(label VARCHAR(80) PATH '$.label')) AS j ON TRUE
    WHERE r.detected_at>=? AND r.detected_at<? AND r.review_status<>'FALSE_POSITIVE'
    AND (?=0 OR r.task_id IN (SELECT id FROM detection_task WHERE line_id=?))
    GROUP BY j.label ORDER BY boxes DESC,j.label
)SQL";

// 告警触发 SQL 见 AlertDao.cpp，审计写入见 LogDao.cpp。
inline constexpr auto Pending =
    "SELECT id,task_id,sample_no,alert_type,channel,message FROM alert_log "
    "WHERE push_status='PENDING' ORDER BY triggered_at,id LIMIT ?";
inline constexpr auto AlertList =
    "SELECT id,task_id,sample_no,alert_type,observed_value,threshold_value,message,"
    "channel,push_status,CAST(triggered_at AS CHAR),CAST(sent_at AS CHAR),error_message "
    "FROM alert_log ORDER BY triggered_at DESC,id DESC LIMIT ?";
inline constexpr auto AlertListByStatus =
    "SELECT id,task_id,sample_no,alert_type,observed_value,threshold_value,message,"
    "channel,push_status,CAST(triggered_at AS CHAR),CAST(sent_at AS CHAR),error_message "
    "FROM alert_log WHERE push_status=? ORDER BY triggered_at DESC,id DESC LIMIT ?";
inline constexpr auto MarkSent =
    "UPDATE alert_log SET push_status='SENT',sent_at=UTC_TIMESTAMP(3),error_message=NULL "
    "WHERE id=? AND push_status='PENDING'";
inline constexpr auto MarkFailed =
    "UPDATE alert_log SET push_status='FAILED',error_message=? WHERE id=? AND push_status='PENDING'";
inline constexpr auto AuditPage =
    "SELECT id,user_id,action,target_type,target_id,result,detail,CAST(operated_at AS CHAR) FROM operation_log "
    "WHERE operated_at>=? AND operated_at<? ORDER BY operated_at DESC,id DESC LIMIT ? OFFSET ?";
} // namespace moduleSql
