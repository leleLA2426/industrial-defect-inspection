-- 兼容 Qt 5.12 自带 SQLite。应用先设置外键和 WAL，再在事务内逐句执行。
CREATE TABLE IF NOT EXISTS sys_user(
 id INTEGER PRIMARY KEY, username TEXT NOT NULL COLLATE NOCASE UNIQUE, display_name TEXT NOT NULL,
 password_hash TEXT, role TEXT NOT NULL CHECK(role IN ('ADMIN','INSPECTOR','SUPERVISOR')),
 is_enabled INTEGER NOT NULL DEFAULT 0, is_deleted INTEGER NOT NULL DEFAULT 0,
 created_at TEXT DEFAULT CURRENT_TIMESTAMP, updated_at TEXT DEFAULT CURRENT_TIMESTAMP,
 CHECK(is_enabled=0 OR (is_deleted=0 AND length(coalesce(password_hash,''))>0))
);
CREATE TABLE IF NOT EXISTS production_line(
 id INTEGER PRIMARY KEY, line_code TEXT NOT NULL UNIQUE, line_name TEXT NOT NULL, location TEXT,
 supervisor_id INTEGER REFERENCES sys_user(id), status TEXT NOT NULL DEFAULT 'IDLE'
);
CREATE TABLE IF NOT EXISTS detection_task(
 id INTEGER PRIMARY KEY, task_code TEXT NOT NULL UNIQUE, task_name TEXT NOT NULL,
 line_id INTEGER NOT NULL REFERENCES production_line(id), model_path TEXT NOT NULL,
 confidence_threshold REAL NOT NULL CHECK(confidence_threshold BETWEEN 0 AND 1),
 nms_threshold REAL NOT NULL CHECK(nms_threshold BETWEEN 0 AND 1),
 yield_threshold REAL NOT NULL CHECK(yield_threshold BETWEEN 0 AND 1),
 yield_window INTEGER NOT NULL CHECK(yield_window>0),
 consecutive_limit INTEGER NOT NULL CHECK(consecutive_limit>0),
 status TEXT NOT NULL DEFAULT 'DRAFT', created_by INTEGER NOT NULL REFERENCES sys_user(id)
);
CREATE TABLE IF NOT EXISTS defect_record(
 id INTEGER PRIMARY KEY, task_id INTEGER NOT NULL REFERENCES detection_task(id),
 sample_no INTEGER NOT NULL CHECK(sample_no>0), image_path TEXT NOT NULL, bbox_json TEXT NOT NULL,
 is_defective INTEGER NOT NULL, defect_class TEXT, confidence REAL,
 inference_ms REAL NOT NULL CHECK(inference_ms>=0), detected_at TEXT NOT NULL,
 review_status TEXT NOT NULL, reviewer_id INTEGER REFERENCES sys_user(id), reviewed_at TEXT, review_note TEXT,
 UNIQUE(task_id,sample_no)
);
-- 旧版 SQLite 不依赖 JSON1 或生成列。在写入同一事务中展开每个框的类别。
CREATE TABLE IF NOT EXISTS defect_box(
 record_id INTEGER NOT NULL REFERENCES defect_record(id), position INTEGER NOT NULL,
 label TEXT NOT NULL, PRIMARY KEY(record_id,position)
);
CREATE INDEX IF NOT EXISTS ix_box_label ON defect_box(label,record_id);
CREATE INDEX IF NOT EXISTS ix_record_time ON defect_record(detected_at,id);
CREATE TABLE IF NOT EXISTS alert_log(
 id INTEGER PRIMARY KEY, task_id INTEGER NOT NULL, sample_no INTEGER NOT NULL, alert_type TEXT NOT NULL,
 observed_value REAL NOT NULL, threshold_value REAL NOT NULL, message TEXT NOT NULL,
 channel TEXT NOT NULL DEFAULT 'IN_APP', push_status TEXT NOT NULL DEFAULT 'PENDING',
 triggered_at TEXT DEFAULT CURRENT_TIMESTAMP, sent_at TEXT, error_message TEXT,
 UNIQUE(task_id,sample_no,alert_type,channel),
 FOREIGN KEY(task_id,sample_no) REFERENCES defect_record(task_id,sample_no)
);
CREATE TABLE IF NOT EXISTS operation_log(
 id INTEGER PRIMARY KEY, user_id INTEGER REFERENCES sys_user(id), action TEXT NOT NULL,
 target_type TEXT NOT NULL, target_id INTEGER, result TEXT NOT NULL, detail TEXT,
 client_ip TEXT, operated_at TEXT DEFAULT CURRENT_TIMESTAMP
);
