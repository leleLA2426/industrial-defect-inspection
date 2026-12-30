#!/usr/bin/env bash
# 仅在已导入 seed.sql 的隔离测试库运行。失败用例即便意外成功也会回滚。
set -euo pipefail
db=(mysql --default-character-set=utf8mb4 --batch --skip-column-names "$@" industrial_inspection)
assert_query() {
    local actual
    actual=$("${db[@]}" -e "$1")
    if [[ "$actual" != "$2" ]]; then
        echo "查询 $1 预期 $2，得到 $actual" >&2
        exit 1
    fi
}
reject() {
    local result
    if result=$("${db[@]}" -e "START TRANSACTION; $1; ROLLBACK;" 2>&1); then
        echo "未拒绝非法数据 $1" >&2
        exit 1
    fi
    if [[ "$result" != *"ERROR $2 "* ]]; then
        echo "$result" >&2
        exit 1
    fi
}

assert_query "SELECT COUNT(*) FROM information_schema.tables WHERE table_schema=DATABASE()" 6
assert_query "SELECT COUNT(DISTINCT role) FROM sys_user WHERE is_deleted=0" 3
assert_query "SELECT COUNT(*) FROM sys_user WHERE is_enabled=1" 0
assert_query "SELECT COUNT(*) FROM production_line" 2
assert_query "SELECT COUNT(*) FROM detection_task" 2
assert_query "SELECT COUNT(*) FROM operation_log" 2
assert_query "SELECT COUNT(*) FROM defect_record WHERE task_id=1" 5
assert_query "SELECT COUNT(*) FROM defect_record WHERE defect_class IS NULL AND confidence IS NULL" 2
assert_query "SELECT COUNT(*) FROM defect_record WHERE id=4 AND defect_class='dent'
              AND confidence=0.93 AND JSON_LENGTH(bbox_json)=2" 1
assert_query "SELECT COUNT(*) FROM alert_log WHERE task_id=1 AND sample_no=5" 2
assert_query "SELECT COUNT(*) FROM alert_log a JOIN detection_task t ON a.task_id=t.id
              WHERE a.alert_type='LOW_YIELD' AND a.threshold_value=t.yield_threshold
              AND a.observed_value=(SELECT AVG(1-is_defective) FROM defect_record
                WHERE task_id=a.task_id AND sample_no<=a.sample_no
                AND sample_no+t.yield_window>a.sample_no HAVING COUNT(*)=5)" 1
assert_query "SELECT COUNT(*) FROM alert_log a JOIN detection_task t ON a.task_id=t.id
              WHERE a.alert_type='CONSECUTIVE_DEFECT' AND a.threshold_value=t.consecutive_limit
              AND a.observed_value=(SELECT COUNT(*) FROM defect_record r
                WHERE r.task_id=a.task_id AND r.sample_no<=a.sample_no AND r.sample_no>
                  (SELECT MAX(sample_no) FROM defect_record WHERE task_id=a.task_id
                    AND sample_no<=a.sample_no AND is_defective=0))" 1

reject "UPDATE detection_task SET nms_threshold=1.1 WHERE id=1" 3819
reject "UPDATE detection_task SET confidence_threshold=-0.1 WHERE id=1" 3819
reject "UPDATE sys_user SET is_enabled=1 WHERE id=4" 3819
reject "UPDATE defect_record SET bbox_json=JSON_SET(bbox_json,'\$[1].w',0) WHERE id=4" 3819
reject "UPDATE defect_record SET bbox_json=JSON_SET(bbox_json,'\$[1].score',1.5) WHERE id=4" 3819
reject "UPDATE defect_record SET review_status='CONFIRMED' WHERE id=4" 3819
reject "UPDATE defect_record SET sample_no=1 WHERE id=2" 1062
reject "UPDATE alert_log SET task_id=2 WHERE id=1" 1452
reject "UPDATE alert_log SET observed_value=0.90 WHERE id=1" 3819
echo "数据库验证通过"
