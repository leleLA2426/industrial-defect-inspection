#pragma once

#include "core/DefectDetector.h"
#include <QThread>
#include <QString>
#include <condition_variable>
#include <mutex>
#include <atomic>
#include <cstdint>

// 光照变换为 contrast * pixel + brightness。blurLength 为水平核长度，1 表示关闭。
struct Disturbance {
    double noiseSigma = 0;
    double contrast = 1;
    double brightness = 0;
    int blurLength = 1;
};

struct BenchmarkRun {
    QString name;
    QString model;
    DetectorConfig detector;
    Disturbance disturbance;
    int fps = 0; // 0 全量无丢帧，正数按实时节拍采集
};

struct BenchmarkPlan {
    QString dataset;
    QString output;
    int capacity = 4;
    int repeats = 1;
    int warmup = 3;
    int seed = 42;
    std::vector<BenchmarkRun> runs; // 第一个工况作为逐帧配对基线
};

struct RunSummary {
    QString name;
    qint64 processed = 0, dropped = 0, peakQueue = 0;
    qint64 boxes = 0, positiveFrames = 0, paired = 0, boxDelta = 0;
    double elapsedMs = 0, fps = 0, offeredFps = 0;
    double meanMs = 0, p95Ms = 0, dropRate = 0;
};

// 从 JSON 读取计划。数据、模型、输出路径均相对计划文件解析。
BenchmarkPlan loadBenchmarkPlan(const QString& path);

// 输入为只读 CV_8UC3，输出独占像素。相同种子和图像可复现同一噪声场。
cv::Mat applyDisturbance(const cv::Mat& bgr, const Disturbance& options, uint64_t seed);

// 一次性异步任务。run 在推理线程内执行，另建一个相机线程。调用方用 start() 启动，
// 收到 QThread::finished 或 wait() 成功后再读取结果。UI 线程不执行推理或等待队列。
class VirtualLineSimulator final : public QThread {
public:
    explicit VirtualLineSimulator(BenchmarkPlan plan, QObject* parent = nullptr);
    ~VirtualLineSimulator() override;
    void cancel(); // 唤醒节拍等待、空队列和满队列等待，正在执行的 Run 完成后退出
    const std::vector<RunSummary>& results() const { return results_; }
    QString errorString() const { return error_; }
    QString reportDirectory() const { return directory_; }

private:
    void run() override;
    const BenchmarkPlan plan_;
    std::vector<RunSummary> results_;
    QString error_, directory_;
    std::atomic<bool> stopped_{false};
    std::mutex mutex_;
    std::condition_variable changed_;
};
