#pragma once

#include "VirtualLineSimulator.h"
#include <QFile>
#include <QStringList>

namespace line_detail {
// 每帧只保存标量，不持有图片。相机写入到达信息，消费者出队后补齐检测指标。
struct FrameStats {
    double arrivalMs = 0, captureMs = 0, queueMs = 0, latencyMs = 0;
    InferenceMetrics detection;
    int boxes = -1; // -1 表示未处理，不能将其计作零缺陷
    int depth = 0;
};

class BenchmarkReport {
public:
    explicit BenchmarkReport(const QString& directory);
    RunSummary append(const BenchmarkPlan& plan, const BenchmarkRun& run,
                      const QStringList& images, const std::vector<FrameStats>& frames,
                      double elapsedMs);
private:
    QFile frames_, summary_;
    std::vector<int> baseline_; // 首个工况的逐帧框数，配对时排除任一侧丢帧
};
} // namespace line_detail
