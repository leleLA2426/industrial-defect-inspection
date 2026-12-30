#include "VirtualLineSimulator.h"
#include <QFile>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace {
[[noreturn]] void invalid(const QString& field)
{
    throw std::invalid_argument(("压测配置无效: " + field).toStdString());
}

QString text(const QJsonValue& value, const QString& field)
{
    const auto result = value.toString().trimmed();
    if (result.isEmpty()) invalid(field);
    return result;
}

double number(const QJsonObject& obj, const QString& key, double fallback)
{
    if (!obj.contains(key)) return fallback;
    if (!obj[key].isDouble()) invalid(key);
    return obj[key].toDouble();
}

int integer(const QJsonObject& obj, const QString& key, int fallback)
{
    const double value = number(obj, key, fallback);
    if (std::trunc(value) != value || value < 0 || value > std::numeric_limits<int>::max())
        invalid(key);
    return static_cast<int>(value);
}
} // namespace

// 各组共享测试集、类别顺序和默认阈值。逐组读取模型、线程、节拍和工况。
BenchmarkPlan loadBenchmarkPlan(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) invalid(file.errorString());
    QJsonParseError error;
    const auto doc = QJsonDocument::fromJson(file.readAll(), &error);
    if (!doc.isObject()) invalid(error.errorString());
    const QDir base = QFileInfo(path).absoluteDir();
    const auto root = doc.object();
    BenchmarkPlan plan;
    plan.dataset = base.absoluteFilePath(text(root["dataset"], "dataset"));
    plan.output = base.absoluteFilePath(text(root["output"], "output"));
    plan.repeats = integer(root, "repeats", plan.repeats);
    plan.capacity = integer(root, "capacity", plan.capacity);
    plan.warmup = integer(root, "warmup", plan.warmup);
    plan.seed = integer(root, "seed", plan.seed);
    DetectorConfig defaults;
    for (const auto& item : root["classes"].toArray())
        defaults.classNames.push_back(text(item, "classes").toStdString());
    if (defaults.classNames.empty()) invalid("classes");
    defaults.confidenceThreshold = float(number(root, "confidence", 0.5));
    defaults.nmsThreshold = float(number(root, "nms", 0.45));
    for (const auto& item : root["runs"].toArray()) {
        const auto obj = item.toObject();
        BenchmarkRun run;
        run.name = text(obj["name"], "name");
        run.model = QDir::cleanPath(base.absoluteFilePath(text(obj["model"], "model")));
        run.fps = integer(obj, "fps", 0);
        run.detector = defaults;
        run.detector.intraOpNumThreads = integer(obj, "threads", 0);
        run.detector.dynamicInputSize = {integer(obj, "width", 640), integer(obj, "height", 640)};
        const auto format = obj.contains("format") ? text(obj["format"], "format") : QString("v8");
        if (format == "v5") run.detector.format = YoloFormat::V5;
        else if (format == "v8_rows") run.detector.format = YoloFormat::V8Rows;
        else if (format != "v8") invalid("format");
        run.disturbance = {number(obj, "noiseSigma", 0), number(obj, "contrast", 1),
                           number(obj, "brightness", 0), integer(obj, "blurLength", 1)};
        plan.runs.push_back(std::move(run));
    }
    return plan;
}
