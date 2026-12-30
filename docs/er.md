# 工业零部件缺陷检测与管理系统 E-R 图

以下 Mermaid 代码可复制到支持 Mermaid 的 Markdown 编辑器。字段类型简写，精度、索引和约束见 [schema.sql](../sql/schema.sql)。

```mermaid
erDiagram
    sys_user |o--o{ production_line : "主管负责"
    sys_user ||--o{ detection_task : "创建"
    production_line ||--o{ detection_task : "配置"
    detection_task ||--o{ defect_record : "逐件检测"
    sys_user |o--o{ defect_record : "人工复核"
    defect_record ||--o{ alert_log : "触发推送"
    sys_user |o--o{ operation_log : "执行操作"

    sys_user {
        bigint id PK
        varchar username UK
        varchar display_name
        varchar password_hash
        enum role "管理员、质检员、产线主管"
        boolean is_enabled
        boolean is_deleted "逻辑删除"
        datetime created_at
        datetime updated_at
    }
    production_line {
        bigint id PK
        varchar line_code UK
        varchar line_name
        varchar location
        bigint supervisor_id FK "可空"
        enum status
        datetime created_at
        datetime updated_at
    }
    detection_task {
        bigint id PK
        varchar task_code UK
        varchar task_name
        bigint line_id FK
        varchar model_path
        decimal confidence_threshold
        decimal nms_threshold
        decimal yield_threshold
        int yield_window
        int consecutive_limit
        enum status
        bigint created_by FK
        datetime created_at
        datetime updated_at
    }
    defect_record {
        bigint id PK
        bigint task_id FK "与 sample_no 联合唯一"
        bigint sample_no
        varchar image_path
        json bbox_json "原图像素坐标框数组"
        boolean is_defective "生成列"
        varchar defect_class "主缺陷生成列"
        decimal confidence "主缺陷生成列"
        decimal inference_ms
        datetime detected_at
        enum review_status
        bigint reviewer_id FK "可空"
        datetime reviewed_at
        varchar review_note
    }
    alert_log {
        bigint id PK
        bigint task_id FK "与 sample_no 构成复合外键"
        bigint sample_no FK
        enum alert_type
        decimal observed_value
        decimal threshold_value
        varchar message
        enum channel
        enum push_status
        datetime triggered_at
        datetime sent_at
        varchar error_message
    }
    operation_log {
        bigint id PK
        bigint user_id FK "系统操作可空"
        varchar action
        varchar target_type
        bigint target_id "按对象类型解释"
        enum result
        json detail
        varchar client_ip
        datetime operated_at
    }
```

- 每条告警通过 `(task_id, sample_no)` 引用一条检测记录。相同样本、告警类型和渠道只能记录一次推送，重试时更新推送状态。
- 复核人、产线主管和审计操作者允许为空。角色授权由 Service 层负责。审计目标可能是不同表的记录，`target_id` 不设置指向单表的外键。
- 任务与产线的绑定在开始检测后应保持不变。更换产线或模型时新建任务，便于追溯历史结果。
