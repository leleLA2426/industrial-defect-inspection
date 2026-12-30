#include "simulator/VirtualLineSimulator.h"
#include "simulator/BenchmarkReport.h"
#include "simulator/FrameQueue.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <opencv2/imgcodecs.hpp>
#include <cmath>
#include <iostream>

namespace {
void check(bool ok, const char* error)
{
    if (!ok) throw std::runtime_error(error);
}

QByteArray read(const QString& path)
{
    QFile f(path);
    check(f.open(QIODevice::ReadOnly), "无法读取 CSV");
    return f.readAll();
}

void write(const QString& path, const QByteArray& bytes)
{
    QFile f(path);
    check(f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size(), "无法生成测试文件");
}
} // namespace

int main(int argc, char** argv) try
{
    QCoreApplication app(argc, argv);
    const auto models = app.arguments().at(1);
    // 固定填满队列，验证拒收新帧、保留原帧以及出队后恢复接收，不依赖硬件快慢。
    line_detail::FrameQueue queue(2);
    check(queue.tryPush({1, {}, {}}) && queue.tryPush({2, {}, {}}) && queue.full() &&
          !queue.tryPush({3, {}, {}}) && queue.size() == 2, "队列满时未拒绝新帧");
    check(queue.pop().index == 1 && queue.tryPush({4, {}, {}}) && queue.pop().index == 2 &&
          queue.pop().index == 4 && queue.empty(), "FIFO 或队列恢复错误");
    const cv::Mat image(40, 64, CV_8UC3, cv::Scalar(51, 102, 204));
    const auto noisy = applyDisturbance(image, {12, 1, 0, 1}, 37);
    check(cv::norm(noisy, image, cv::NORM_INF) > 0, "噪声未生效");
    check(cv::norm(noisy, applyDisturbance(image, {12, 1, 0, 1}, 37), cv::NORM_INF) == 0,
          "固定种子未复现");
    const auto dark = applyDisturbance(image, {0, 0.5, -5, 1}, 1);
    check(dark.at<cv::Vec3b>(0, 0)[2] == 97 && image.at<cv::Vec3b>(0, 0)[2] == 204,
          "亮度、对比度或原图所有权错误");
    cv::Mat impulse = cv::Mat::zeros(5, 7, CV_8UC3);
    impulse.at<cv::Vec3b>(2, 3)[0] = 255;
    auto blur = applyDisturbance(impulse, {0, 1, 0, 3}, 42);
    check(blur.at<cv::Vec3b>(2, 2)[0] == 85 && blur.at<cv::Vec3b>(1, 3)[0] == 0,
          "运动模糊方向或归一化错误");

    QTemporaryDir temp;
    check(temp.isValid(), "测试目录创建失败");
    std::vector<uchar> bytes;
    cv::imencode(".png", image, bytes);
    const QByteArray png(reinterpret_cast<const char*>(bytes.data()), qsizetype(bytes.size()));
    write(temp.filePath("b.png"), png);
    write(temp.filePath("a,零件.png"), png);
    write(temp.filePath("plan.json"), R"({
        "dataset":".","output":"reports","classes":["scratch","dent"],
        "repeats":4,"warmup":1,"capacity":1,"confidence":0.75,
        "runs":[{"name":"clean","model":"base.onnx","threads":1},
                {"name":"dark","model":"base.onnx","brightness":-100,"threads":2},
                {"name":"live","model":"base.onnx","fps":60,"threads":1}]
    })");
    check(QFile::copy(models + "/v8.onnx", temp.filePath("base.onnx")), "测试模型复制失败");
    auto plan = loadBenchmarkPlan(temp.filePath("plan.json"));
    // 20 个延迟样本中第 19 项是 P95。额外一帧丢弃，不能给它补零延迟。
    {
        line_detail::BenchmarkReport report(temp.path());
        std::vector<line_detail::FrameStats> rows(21);
        for (int i = 0; i < 20; ++i) {
            rows[i].boxes = 1;
            rows[i].latencyMs = 20 - i;
        }
        rows.back().arrivalMs = 100;
        const auto s = report.append(plan, plan.runs.front(), {"part.png"}, rows, 200);
        check(s.meanMs == 10.5 && s.p95Ms == 19 && s.fps == 100 && s.offeredFps == 210
              && std::abs(s.dropRate - 1.0 / 21) < 1e-8, "统计口径错误");
    }
    VirtualLineSimulator sim(plan);
    sim.start();
    check(sim.wait(15000), "流水线无法结束");
    if (!sim.errorString().isEmpty()) throw std::runtime_error(sim.errorString().toStdString());
    const auto& stats = sim.results();
    check(stats.size() == 3 && stats[0].processed == 8 && stats[0].boxes == 16 &&
          stats[0].dropped == 0 && stats[0].peakQueue == 1, "全量模式计数错误");
    check(stats[1].boxes == 8 && stats[1].paired == 8 && stats[1].boxDelta == -8,
          "基线配对错误");
    check(stats[2].processed + stats[2].dropped == 8 && stats[2].elapsedMs >= 115 &&
          stats[2].fps > 0 && stats[2].p95Ms > 0, "节拍或延迟错误");
    const auto frames = read(sim.reportDirectory() + "/frames.csv");
    const auto summary = read(sim.reportDirectory() + "/summary.csv");
    check(frames.count('\n') == 25 && frames.contains("\"a,零件.png\"") &&
          summary.count('\n') == 4 && summary.contains("p95_ms") &&
          summary.contains("format,dynamic_width,dynamic_height"), "CSV 列、文件名或配置记录错误");

    // 放大预处理负荷，观察实时压力。操作系统可能限制供帧率，丢帧数取决于实际调度。
    plan.runs.resize(1);
    auto& run = plan.runs[0];
    run.model = models + "/v8_rows.onnx";
    run.detector.format = YoloFormat::V8Rows;
    run.detector.dynamicInputSize = {2560, 2560};
    run.fps = 1000;
    plan.repeats = 12;
    VirtualLineSimulator slow(plan);
    slow.start();
    check(slow.wait(15000) && slow.errorString().isEmpty(), "过载测试失败");
    const auto overload = slow.results().at(0);
    std::cout << "processed=" << overload.processed << " dropped=" << overload.dropped
              << " peak=" << overload.peakQueue << " paired=" << overload.paired
              << " offered_fps=" << overload.offeredFps
              << " csv_drops=" << read(slow.reportDirectory() + "/frames.csv").count(",dropped,") << '\n';
    check(overload.processed > 0 && overload.processed + overload.dropped == 24 &&
          std::abs(overload.dropRate - double(overload.dropped) / 24) < 1e-8 &&
          overload.peakQueue == 1 && overload.paired == overload.processed &&
          read(slow.reportDirectory() + "/frames.csv").count(",dropped,") == overload.dropped,
          "限长或丢帧统计错误");

    run.fps = 1;
    run.detector.dynamicInputSize = {8, 8};
    VirtualLineSimulator interrupted(plan);
    interrupted.start();
    QThread::msleep(50);
    interrupted.cancel();
    check(interrupted.wait(1000) && interrupted.results().empty(), "取消未唤醒线程");
    run.fps = 0;
    write(temp.filePath("z.png"), "broken");
    VirtualLineSimulator broken(plan);
    broken.start();
    check(broken.wait(5000) && !broken.errorString().isEmpty(), "损坏图像未上报");
    std::cout << "VirtualLineSimulator checks passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
