#pragma once

#include <opencv2/core.hpp>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

// 坐标以原图左上角为原点。字符串和矩形按值保存，推理结束后不依赖模型缓冲区。
struct DetectionResult {
    int classId = -1;
    std::string className;
    float confidence = 0.f;
    cv::Rect box;
};

// 仅计单次 detect 的耗时，不含加载模型、文件读写或绘图。
struct InferenceMetrics {
    double preprocessMs = 0;
    double inferenceMs = 0;
    double postprocessMs = 0;
};

enum class ExecutionProvider { CPU, CUDA };
enum class YoloFormat {
    V8,      // [1, 4+C, N]，框坐标后直接跟各类概率
    V8Rows,  // [1, N, 4+C]
    V5       // [1, N, 5+C]，第 5 个值为目标存在概率
};

struct DetectorConfig {
    std::vector<std::string> classNames; // 必填，顺序对应训练集类别 ID
    float confidenceThreshold = 0.5f;
    float nmsThreshold = 0.45f;
    int intraOpNumThreads = 0;           // 0 使用 ONNX Runtime 默认值
    ExecutionProvider provider = ExecutionProvider::CPU;
    int cudaDeviceId = 0;
    cv::Size dynamicInputSize{640, 640}; // 仅替代模型中的动态宽高，静态维度优先
    YoloFormat format = YoloFormat::V8;
};

// 无 Qt 依赖的同步检测引擎。每个工作线程独占一个实例，避免并发修改会话及复用缓冲区。
// 参数、模型、张量不合法时抛出标准异常，调用方应在线程入口捕获并上报。
class DefectDetector final {
public:
    DefectDetector();
    ~DefectDetector();
    DefectDetector(const DefectDetector&) = delete;
    DefectDetector& operator=(const DefectDetector&) = delete;

    // 复制配置并创建新会话。新模型校验成功后才替换旧会话。
    void loadModel(const std::filesystem::path& path, const DetectorConfig& config);
    // 由检测线程在两帧之间调用，仅更新后处理阈值，避免重新加载模型。
    void setConfidenceThreshold(float threshold);

    // 只读借用 CV_8UC3 图像。返回按置信度降序排列的有效框，无缺陷时返回空数组。
    std::vector<DetectionResult> detect(const cv::Mat& bgr, InferenceMetrics& metrics);

    // 按类别贪心非极大值抑制（NMS）：按置信度降序保留，仅抑制同类别且 IoU 严格大于阈值的重叠框。
    // 跨类别重叠框保留；空输入返回空数组；阈值不在 [0, 1] 时抛出 std::invalid_argument。
    static std::vector<DetectionResult> applyNms(std::vector<DetectionResult> candidates,
                                                 float iouThreshold);

    // 原地修改传入图像的像素。需要保留原图时，调用方先用 clone() 深拷贝。
    static void drawDetections(cv::Mat& bgr, const std::vector<DetectionResult>& results);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_; // 隔离 ONNX Runtime 类型，析构时释放会话和工作区
};
