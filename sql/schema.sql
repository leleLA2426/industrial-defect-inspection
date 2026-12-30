-- MySQL 8.0.17+。使用 JSON_SCHEMA_VALID 校验每个框，依赖强制执行的 CHECK。
-- 新库初始化脚本。重复运行保留现有表和数据，不负责迁移已有表结构。
SET NAMES utf8mb4;
SET time_zone = '+00:00';
CREATE DATABASE IF NOT EXISTS industrial_inspection
  CHARACTER SET utf8mb4 COLLATE utf8mb4_0900_ai_ci;
USE industrial_inspection;

CREATE TABLE IF NOT EXISTS sys_user (
  id BIGINT UNSIGNED AUTO_INCREMENT PRIMARY KEY,
  username VARCHAR(64) NOT NULL,
  display_name VARCHAR(80) NOT NULL,
  password_hash VARCHAR(255) CHARACTER SET ascii COLLATE ascii_bin NULL
    COMMENT '带算法、参数和盐的密码哈希，未配置时禁止登录',
  role ENUM('ADMIN','INSPECTOR','SUPERVISOR') NOT NULL
    COMMENT '管理员、质检员、产线主管',
  is_enabled BOOLEAN NOT NULL DEFAULT FALSE,
  is_deleted BOOLEAN NOT NULL DEFAULT FALSE COMMENT '逻辑删除后保留历史引用',
  created_at DATETIME(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
  updated_at DATETIME(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3) ON UPDATE CURRENT_TIMESTAMP(3),
  UNIQUE KEY uk_user_name (username),
  CONSTRAINT ck_user_name CHECK (CHAR_LENGTH(TRIM(username)) > 0),
  CONSTRAINT ck_user_state CHECK (is_enabled IN (0,1) AND is_deleted IN (0,1)
    AND (is_enabled = 0 OR (is_deleted = 0 AND password_hash IS NOT NULL
                           AND CHAR_LENGTH(TRIM(password_hash)) > 0)))
) ENGINE=InnoDB COMMENT='用户及角色，用户名删除后不复用';

CREATE TABLE IF NOT EXISTS production_line (
  id BIGINT UNSIGNED AUTO_INCREMENT PRIMARY KEY,
  line_code VARCHAR(40) NOT NULL,
  line_name VARCHAR(100) NOT NULL,
  location VARCHAR(160) NULL,
  supervisor_id BIGINT UNSIGNED NULL,
  status ENUM('IDLE','RUNNING','MAINTENANCE','DISABLED') NOT NULL DEFAULT 'IDLE',
  created_at DATETIME(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
  updated_at DATETIME(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3) ON UPDATE CURRENT_TIMESTAMP(3),
  UNIQUE KEY uk_line_code (line_code),
  CONSTRAINT fk_line_supervisor FOREIGN KEY (supervisor_id) REFERENCES sys_user(id)
) ENGINE=InnoDB COMMENT='生产线';

CREATE TABLE IF NOT EXISTS detection_task (
  id BIGINT UNSIGNED AUTO_INCREMENT PRIMARY KEY,
  task_code VARCHAR(64) NOT NULL,
  task_name VARCHAR(120) NOT NULL,
  line_id BIGINT UNSIGNED NOT NULL,
  model_path VARCHAR(512) NOT NULL COMMENT '相对应用资源根目录的 ONNX 文件路径',
  confidence_threshold DECIMAL(6,5) NOT NULL DEFAULT 0.50000,
  nms_threshold DECIMAL(6,5) NOT NULL DEFAULT 0.45000 COMMENT 'NMS 的 IoU 阈值',
  yield_threshold DECIMAL(6,5) NOT NULL DEFAULT 0.95000 COMMENT '良率下限，0.95 表示 95%',
  yield_window INT UNSIGNED NOT NULL DEFAULT 100 COMMENT '凑满最近 N 件才计算良率',
  consecutive_limit INT UNSIGNED NOT NULL DEFAULT 3 COMMENT '连续不合格件数阈值',
  status ENUM('DRAFT','RUNNING','PAUSED','FINISHED') NOT NULL DEFAULT 'DRAFT',
  created_by BIGINT UNSIGNED NOT NULL,
  created_at DATETIME(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
  updated_at DATETIME(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3) ON UPDATE CURRENT_TIMESTAMP(3),
  UNIQUE KEY uk_task_code (task_code),
  KEY ix_task_line_status (line_id, status),
  CONSTRAINT fk_task_line FOREIGN KEY (line_id) REFERENCES production_line(id),
  CONSTRAINT fk_task_creator FOREIGN KEY (created_by) REFERENCES sys_user(id),
  CONSTRAINT ck_task_model CHECK (CHAR_LENGTH(TRIM(model_path)) > 0),
  CONSTRAINT ck_task_thresholds CHECK (confidence_threshold BETWEEN 0 AND 1
    AND nms_threshold BETWEEN 0 AND 1 AND yield_threshold BETWEEN 0 AND 1),
  CONSTRAINT ck_task_limits CHECK (yield_window > 0 AND consecutive_limit > 0)
) ENGINE=InnoDB COMMENT='检测任务与告警规则';

-- 单件可能存在多个缺陷。应用将 NMS 后的框按置信度降序排列，首框为主要缺陷。
-- x、y 为原图左上角像素坐标，w、h 为像素宽高。合格件传 JSON_ARRAY()。
CREATE TABLE IF NOT EXISTS defect_record (
  id BIGINT UNSIGNED AUTO_INCREMENT PRIMARY KEY,
  task_id BIGINT UNSIGNED NOT NULL,
  sample_no BIGINT UNSIGNED NOT NULL COMMENT '任务内采集序号，用于排序和防止重复写入',
  image_path VARCHAR(512) NOT NULL,
  bbox_json JSON NOT NULL,
  is_defective BOOLEAN GENERATED ALWAYS AS (JSON_LENGTH(bbox_json) > 0) STORED,
  defect_class VARCHAR(80) GENERATED ALWAYS AS
    (JSON_UNQUOTE(JSON_EXTRACT(bbox_json, '$[0].label'))) STORED,
  confidence DECIMAL(7,6) GENERATED ALWAYS AS
    (CAST(JSON_UNQUOTE(JSON_EXTRACT(bbox_json, '$[0].score')) AS DECIMAL(7,6))) STORED,
  inference_ms DECIMAL(12,3) NOT NULL COMMENT '单件推理耗时，单位毫秒',
  detected_at DATETIME(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
  review_status ENUM('PENDING','CONFIRMED','FALSE_POSITIVE','MISSED','NOT_REQUIRED')
    NOT NULL DEFAULT 'PENDING' COMMENT '待复核、确认缺陷、误检、漏检、免复核',
  reviewer_id BIGINT UNSIGNED NULL,
  reviewed_at DATETIME(3) NULL,
  review_note VARCHAR(500) NULL,
  UNIQUE KEY uk_record_sample (task_id, sample_no),
  KEY ix_record_time (task_id, detected_at),
  KEY ix_record_review (review_status, detected_at),
  KEY ix_record_class (defect_class, detected_at),
  CONSTRAINT fk_record_task FOREIGN KEY (task_id) REFERENCES detection_task(id),
  CONSTRAINT fk_record_reviewer FOREIGN KEY (reviewer_id) REFERENCES sys_user(id),
  CONSTRAINT ck_record_values CHECK (sample_no > 0 AND inference_ms >= 0
    AND CHAR_LENGTH(TRIM(image_path)) > 0),
  CONSTRAINT ck_record_boxes CHECK (JSON_SCHEMA_VALID(
    '{"type":"array","items":{"type":"object",
      "required":["label","score","x","y","w","h"],
      "properties":{
        "label":{"type":"string","minLength":1,"maxLength":80},
        "score":{"type":"number","minimum":0,"maximum":1},
        "x":{"type":"integer","minimum":0},"y":{"type":"integer","minimum":0},
        "w":{"type":"integer","minimum":1},"h":{"type":"integer","minimum":1}
      }}}', bbox_json)),
  CONSTRAINT ck_record_review CHECK (
    (review_status IN ('PENDING','NOT_REQUIRED') AND reviewer_id IS NULL AND reviewed_at IS NULL)
    OR (review_status IN ('CONFIRMED','FALSE_POSITIVE','MISSED')
      AND reviewer_id IS NOT NULL AND reviewed_at IS NOT NULL AND reviewed_at >= detected_at)),
  CONSTRAINT ck_record_verdict CHECK (
    review_status IN ('PENDING','NOT_REQUIRED')
    OR (review_status IN ('CONFIRMED','FALSE_POSITIVE') AND JSON_LENGTH(bbox_json) > 0)
    OR (review_status = 'MISSED' AND JSON_LENGTH(bbox_json) = 0))
) ENGINE=InnoDB COMMENT='逐件检测结果，原判与人工复核分开保存';

-- 复合外键保证触发样本属于该任务，禁止跨任务引用。
CREATE TABLE IF NOT EXISTS alert_log (
  id BIGINT UNSIGNED AUTO_INCREMENT PRIMARY KEY,
  task_id BIGINT UNSIGNED NOT NULL,
  sample_no BIGINT UNSIGNED NOT NULL COMMENT '触发告警的采集序号',
  alert_type ENUM('LOW_YIELD','CONSECUTIVE_DEFECT') NOT NULL,
  observed_value DECIMAL(15,5) NOT NULL COMMENT '当时的良率或连续不合格件数',
  threshold_value DECIMAL(15,5) NOT NULL COMMENT '触发时的阈值快照',
  message VARCHAR(500) NOT NULL,
  channel ENUM('IN_APP','EMAIL','WEBHOOK') NOT NULL DEFAULT 'IN_APP',
  push_status ENUM('PENDING','SENT','FAILED') NOT NULL DEFAULT 'PENDING',
  triggered_at DATETIME(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
  sent_at DATETIME(3) NULL,
  error_message VARCHAR(500) NULL,
  UNIQUE KEY uk_alert_event (task_id, sample_no, alert_type, channel),
  KEY ix_alert_delivery (push_status, triggered_at),
  CONSTRAINT fk_alert_sample FOREIGN KEY (task_id, sample_no)
    REFERENCES defect_record(task_id, sample_no),
  CONSTRAINT ck_alert_rule CHECK (
    (alert_type = 'LOW_YIELD' AND observed_value >= 0
      AND observed_value < threshold_value AND threshold_value <= 1)
    OR (alert_type = 'CONSECUTIVE_DEFECT' AND observed_value >= threshold_value
      AND threshold_value >= 1 AND observed_value = FLOOR(observed_value)
      AND threshold_value = FLOOR(threshold_value))),
  CONSTRAINT ck_alert_sent CHECK (
    (push_status = 'SENT' AND sent_at IS NOT NULL AND sent_at >= triggered_at)
    OR (push_status IN ('PENDING','FAILED') AND sent_at IS NULL))
) ENGINE=InnoDB COMMENT='告警触发及推送结果';

CREATE TABLE IF NOT EXISTS operation_log (
  id BIGINT UNSIGNED AUTO_INCREMENT PRIMARY KEY,
  user_id BIGINT UNSIGNED NULL COMMENT '自动任务或未知用户可为空',
  action VARCHAR(64) NOT NULL,
  target_type VARCHAR(64) NOT NULL COMMENT '业务对象类型',
  target_id BIGINT UNSIGNED NULL COMMENT '多态对象标识，保留历史值',
  result ENUM('SUCCESS','FAILURE') NOT NULL,
  detail JSON NULL COMMENT '脱敏操作摘要，禁止写入密码和令牌',
  client_ip VARCHAR(45) NULL,
  operated_at DATETIME(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
  KEY ix_operation_user_time (user_id, operated_at),
  KEY ix_operation_target (target_type, target_id, operated_at),
  CONSTRAINT fk_operation_user FOREIGN KEY (user_id) REFERENCES sys_user(id)
) ENGINE=InnoDB COMMENT='操作审计日志，应用仅追加';
