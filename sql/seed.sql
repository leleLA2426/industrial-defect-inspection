-- 仅供新建的测试库执行一次。固定编号便于核对外键，遇到冲突应停止并回滚。
-- 账号未设置密码，全部禁用。模型路径和图片路径均为演示值。
SET NAMES utf8mb4;
SET time_zone = '+00:00';
USE industrial_inspection;
START TRANSACTION;

INSERT INTO sys_user (id, username, display_name, role, is_deleted) VALUES
  (1, 'demo_admin', '测试管理员', 'ADMIN', 0),
  (2, 'demo_inspector', '测试质检员', 'INSPECTOR', 0),
  (3, 'demo_supervisor', '测试产线主管', 'SUPERVISOR', 0),
  (4, 'demo_retired', '离岗质检员', 'INSPECTOR', 1);

INSERT INTO production_line (id, line_code, line_name, location, supervisor_id, status) VALUES
  (1, 'L01', '轴承外观检测线', '一号车间', 3, 'RUNNING'),
  (2, 'L02', '齿轮外观检测线', '二号车间', 3, 'IDLE');

INSERT INTO detection_task
  (id, task_code, task_name, line_id, model_path, confidence_threshold, nms_threshold,
   yield_threshold, yield_window, consecutive_limit, status, created_by, created_at) VALUES
  (1, 'T001', '轴承表面缺陷检测', 1, 'models/bearing.onnx', 0.50, 0.45,
   0.90, 5, 3, 'RUNNING', 1, '2026-01-12 00:00:00'),
  (2, 'T002', '齿轮外观抽检', 2, 'models/gear.onnx', 0.60, 0.40,
   0.95, 100, 4, 'DRAFT', 1, '2026-01-12 00:01:00');

-- 前两件合格，后面连续三件不合格。第 4 件含两个缺陷，只计一件不合格。
INSERT INTO defect_record
  (id, task_id, sample_no, image_path, bbox_json, inference_ms, detected_at,
   review_status, reviewer_id, reviewed_at, review_note) VALUES
  (1, 1, 1, 'data/L01/001.jpg', JSON_ARRAY(), 12.300, '2026-01-12 00:05:01',
   'NOT_REQUIRED', NULL, NULL, NULL),
  (2, 1, 2, 'data/L01/002.jpg', JSON_ARRAY(), 11.700, '2026-01-12 00:05:02',
   'NOT_REQUIRED', NULL, NULL, NULL),
  (3, 1, 3, 'data/L01/003.jpg',
   '[{"label":"scratch","score":0.96,"x":32,"y":40,"w":75,"h":9}]',
   13.450, '2026-01-12 00:05:03', 'CONFIRMED', 2, '2026-01-12 00:06:00', '确认划痕'),
  (4, 1, 4, 'data/L01/004.jpg',
   '[{"label":"dent","score":0.93,"x":62,"y":45,"w":21,"h":22},
     {"label":"scratch","score":0.82,"x":18,"y":12,"w":6,"h":19}]',
   14.100, '2026-01-12 00:05:04', 'PENDING', NULL, NULL, NULL),
  (5, 1, 5, 'data/L01/005.jpg',
   '[{"label":"crack","score":0.91,"x":48,"y":65,"w":12,"h":58}]',
   12.950, '2026-01-12 00:05:05', 'PENDING', NULL, NULL, NULL);

INSERT INTO alert_log
  (id, task_id, sample_no, alert_type, observed_value, threshold_value, message,
   push_status, triggered_at, sent_at) VALUES
  (1, 1, 5, 'LOW_YIELD', 0.40, 0.90, '最近 5 件良率为 40%，低于 90%',
   'SENT', '2026-01-12 00:05:05', '2026-01-12 00:05:06'),
  (2, 1, 5, 'CONSECUTIVE_DEFECT', 3, 3, '已连续检出 3 件不合格品',
   'PENDING', '2026-01-12 00:05:05', NULL);

INSERT INTO operation_log
  (id, user_id, action, target_type, target_id, result, detail, client_ip, operated_at) VALUES
  (1, 1, 'CREATE_TASK', 'detection_task', 1, 'SUCCESS',
   JSON_OBJECT('task_code','T001'), '127.0.0.1', '2026-01-12 00:00:00'),
  (2, 2, 'REVIEW', 'defect_record', 3, 'SUCCESS',
   JSON_OBJECT('review_status','CONFIRMED'), '127.0.0.1', '2026-01-12 00:06:00');
COMMIT;
