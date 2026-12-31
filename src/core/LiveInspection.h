#pragma once
#include "model/BusinessTypes.h"
#include <QThread>
#include <atomic>
#include <functional>
#include <optional>

// start 前复制所有参数。示例发生器只产生图像，不访问窗口对象。
struct LiveConfig {
    enum Source { Sample, Folder, Camera } source = Sample;
    QString folder, model;
    DetectorConfig detector;
    std::function<cv::Mat(bool)> sample;
    std::optional<Session> writer;
    Id task = 0;
};
struct LiveFrame {
    cv::Mat bgr;
    std::vector<DetectionResult> results;
    InferenceMetrics times;
    int count = 0, rejected = 0;
    QString fileName;
    int totalFiles = 0;
    double fps = 0;
};

// 工作线程独占相机和 ONNX 会话。主线程仅修改原子阈值、确认画面和请求停止。
class LiveInspection final : public QThread {
public:
    using Preview = std::function<void(LiveFrame)>;
    LiveInspection(LiveConfig config, Preview preview, QObject* parent);
    void setThreshold(int percent) { threshold_.store(percent); }
    void acknowledge() { pending_.store(false); }
    QString errorAfterWait() const { return error_; }
private:
    void run() override;
    void inspect();
    const LiveConfig config_;
    const Preview preview_;
    std::atomic<int> threshold_{50};
    std::atomic<bool> pending_{false};
    QString error_;
};
