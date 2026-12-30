#pragma once
#include "core/DefectDetector.h"
#include <QDateTime>
#include <QJsonArray>
#include <QString>
#include <QVector>
#include <utility>

using Id = quint64;
enum class Role { Admin, Inspector, Supervisor };
enum class Permission { Read, ManageUsers, ManageTasks, Record, Review, ViewAudit };

struct UserFields {
    QString username, displayName;
    Role role = Role::Inspector;
    bool enabled = true;
};
struct UserInfo : UserFields {
    Id id = 0;
};

// 仅认证成功的 UserService 能签发。每次写入重新检查数据库中的角色和账号状态。
class Session final {
public:
    Id id() const { return id_; }
private:
    friend class UserService;
    Session(Id id, QByteArray tag) : id_(id), credentialTag_(std::move(tag)) {}
    Id id_;
    QByteArray credentialTag_;
};

// 入库只复制推理结果与路径，不传递 cv::Mat 或数据库句柄。
struct DefectInput {
    Id taskId = 0, sampleNo = 0;
    QString imagePath;
    QDateTime detectedAt;
    double inferenceMs = 0;
    std::vector<DetectionResult> detections;
};

struct DefectFilter {
    QDateTime from, until; // 未设置时不限制，设置时使用左闭右开区间
    Id lineId = 0;         // 0 表示全部产线
    QString defectClass;   // 匹配 JSON 中任意一个框
    bool includeFalsePositives = false;
};

enum class Review { Confirm, FalsePositive, Missed };

struct DefectRecord {
    Id id = 0, taskId = 0, sampleNo = 0, lineId = 0, reviewerId = 0;
    QString imagePath, mainClass, reviewStatus, reviewNote;
    QDateTime detectedAt, reviewedAt;
    double inferenceMs = 0, confidence = 0;
    QJsonArray boxes;
};
struct DefectPage {
    qint64 total = 0;
    QVector<DefectRecord> rows;
};

struct Thresholds {
    double confidence = 0.5, nms = 0.45, minYield = 0.95;
    int window = 100, consecutive = 3;
};
