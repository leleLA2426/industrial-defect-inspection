#include "core/DefectDetector.h"

#include <opencv2/imgcodecs.hpp>
#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {
void require(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}

template<class F>
void expectFailure(F operation, const char* expected)
{
    try {
        operation();
    } catch (const std::exception& e) {
        if (std::string(e.what()).find(expected) != std::string::npos) return;
        throw;
    }
    throw std::runtime_error("未拒绝无效输入");
}

bool near(float actual, float expected)
{
    return std::abs(actual - expected) < 1e-5f;
}
} // namespace

// 三个微型模型直接由 ONNX Runtime 执行，无需 Qt、摄像机或生产权重。
int main(int argc, char** argv) try
{
    require(argc == 2, "缺少测试模型目录");
    const std::filesystem::path dir(argv[1]);
    DetectorConfig config;
    config.classNames = {"scratch", "dent"};
    config.intraOpNumThreads = 1;
    config.confidenceThreshold = 0.5f;
    config.nmsThreshold = 0.45f;
    DefectDetector detector;
    InferenceMetrics metrics;
    // 取非连续 ROI，16×10 等比缩至 8×5，上下各补 1、2 行。
    cv::Mat backing(12, 19, CV_8UC3, cv::Scalar(51, 102, 204));
    cv::Mat image = backing(cv::Rect(1, 1, 16, 10));
    expectFailure([&]{ detector.detect(image, metrics); }, "未加载");
    expectFailure([&]{ detector.loadModel(dir / "absent.onnx", config); }, "模型文件");
    detector.loadModel(dir / "v8.onnx", config);
    expectFailure([&]{ detector.detect({}, metrics); }, "图像为空");
    expectFailure([&]{ detector.detect(cv::Mat(4, 4, CV_8UC1), metrics); }, "CV_8UC3");

    const auto results = detector.detect(image, metrics);
    require(results.size() == 3, "同类 NMS、置信度过滤或补边过滤错误");
    detector.setConfidenceThreshold(0.95f);
    require(detector.detect(image, metrics).empty(), "动态阈值未生效");
    detector.setConfidenceThreshold(0.5f);
    require(results[0].className == "dent" && results[0].classId == 1 &&
            near(results[0].confidence, 0.9f), "类别或排序错误");
    require(results[1].classId == 0 && near(results[1].confidence, 0.8f),
            "红色通道或归一化错误");
    require(results[0].box == cv::Rect(4, 2, 8, 6) && results[0].box == results[1].box,
            "逆变换错误或跨类别误抑制");
    require(results[2].box == cv::Rect(0, 0, 2, 2), "边界裁剪错误");
    require(metrics.preprocessMs >= 0 && metrics.inferenceMs >= 0 &&
            metrics.postprocessMs >= 0, "耗时无效");
    cv::Mat marked = image.clone();
    DefectDetector::drawDetections(marked, results);
    require(cv::norm(image, marked, cv::NORM_INF) > 0, "标注未生效");
    cv::Mat sample(400, 640, CV_8UC3, cv::Scalar(51, 102, 204));
    const auto large = detector.detect(sample, metrics);
    require(large.size() == 3 && large[0].box == cv::Rect(160, 80, 320, 240),
            "大图坐标还原错误");
    require(cv::imwrite("fixture.png", sample), "测试图片保存失败");
    auto both = sample.clone();
    auto single = sample.clone();
    DefectDetector::drawDetections(both, {large[0], large[1]});
    DefectDetector::drawDetections(single, {large[1]});
    require(cv::norm(both, single, cv::NORM_INF) > 0, "相同位置的不同标签互相覆盖");
    cv::Mat dark(10, 16, CV_8UC3, cv::Scalar::all(0));
    const auto next = detector.detect(dark, metrics);
    require(next.size() == 3 && near(next[1].confidence, 0.7f), "重用缓冲区时读取了上一张图像");

    config.nmsThreshold = 1.f;
    detector.loadModel(dir / "v8.onnx", config);
    require(detector.detect(image, metrics).size() == 4, "NMS 阈值未生效");
    config.nmsThreshold = 0.45f;

    config.confidenceThreshold = 0.15f;
    detector.loadModel(dir / "v8.onnx", config);
    const auto probes = detector.detect(image, metrics);
    require(probes.size() == 6 && near(probes[3].confidence, 114.f / 255.f) &&
            near(probes[4].confidence, 0.4f) && near(probes[5].confidence, 0.2f),
            "补边像素、绿色或蓝色通道错误");
    config.confidenceThreshold = 1.f;
    detector.loadModel(dir / "v8.onnx", config);
    require(detector.detect(image, metrics).empty(), "无缺陷时应返回空列表");

    config.confidenceThreshold = 0.5f;
    config.dynamicInputSize = {8, 8};
    config.format = YoloFormat::V5;
    detector.loadModel(dir / "v5.onnx", config);
    auto portrait = cv::Mat(16, 8, CV_8UC3, cv::Scalar::all(0));
    const auto v5 = detector.detect(portrait, metrics);
    require(v5.size() == 1 && near(v5[0].confidence, 0.6f) &&
            v5[0].box == cv::Rect(0, 4, 8, 8), "动态尺寸、横向补边或目标分数错误");
    config.format = YoloFormat::V8Rows;
    detector.loadModel(dir / "v8_rows.onnx", config);
    require(near(detector.detect(portrait, metrics).at(0).confidence, 0.75f), "行布局错误");
    config.classNames.push_back("crack");
    expectFailure([&]{ detector.loadModel(dir / "v8_rows.onnx", config); }, "输出维度");
    require(detector.detect(portrait, metrics).size() == 1, "重载失败后旧模型应可用");
    config.nmsThreshold = -1.f;
    expectFailure([&]{ detector.loadModel(dir / "v8_rows.onnx", config); }, "阈值");
    config.nmsThreshold = 0.5f;
    config.intraOpNumThreads = -1;
    expectFailure([&]{ detector.loadModel(dir / "v8_rows.onnx", config); }, "线程");
    std::cout << "DefectDetector checks passed\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
