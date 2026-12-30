#include "core/DefectDetector.h"
#include <opencv2/imgcodecs.hpp>
#include <iostream>
#include <stdexcept>

// 参数依次为模型、原图、输出图和按训练时 ID 排列的类别名。默认使用 YOLOv8 CPU。
int main(int argc, char** argv) try
{
    if (argc < 5) {
        std::cerr << "Usage: main_test model.onnx input.jpg output.jpg class0 [class1 ...]\n";
        return 2;
    }
    DetectorConfig config;
    config.classNames.assign(argv + 4, argv + argc);
    config.intraOpNumThreads = 2;
    DefectDetector detector;
    detector.loadModel(argv[1], config);
    auto image = cv::imread(argv[2], cv::IMREAD_COLOR);
    InferenceMetrics ms;
    const auto results = detector.detect(image, ms);
    for (const auto& item : results)
        std::cout << item.className << ' ' << item.confidence << ' ' << item.box << '\n';
    DefectDetector::drawDetections(image, results);
    if (!cv::imwrite(argv[3], image)) throw std::runtime_error("无法保存标注图");
    std::cout << "detections=" << results.size() << " preprocess=" << ms.preprocessMs
              << " ms inference=" << ms.inferenceMs << " ms postprocess="
              << ms.postprocessMs << " ms\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
