#include "DefectDetector.h"

#include <onnxruntime_cxx_api.h>
#include <opencv2/imgproc.hpp>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <limits>
#include <map>
#include <stdexcept>
#include <utility>

namespace {
using Clock = std::chrono::steady_clock;
using Shape = std::vector<int64_t>;

double milliseconds(Clock::time_point from, Clock::time_point to)
{
    return std::chrono::duration<double, std::milli>(to - from).count();
}

void checkImage(const cv::Mat& image)
{
    if (image.empty()) throw std::invalid_argument("输入图像为空");
    if (image.dims != 2 || image.type() != CV_8UC3)
        throw std::invalid_argument("输入必须是 CV_8UC3 的 BGR 图像");
}

void checkConfig(const DetectorConfig& cfg)
{
    const auto valid = [](float x) { return x >= 0.f && x <= 1.f; };
    if (!valid(cfg.confidenceThreshold) || !valid(cfg.nmsThreshold))
        throw std::invalid_argument("置信度和 NMS 阈值必须在 [0,1] 内");
    if (cfg.intraOpNumThreads < 0 || cfg.cudaDeviceId < 0)
        throw std::invalid_argument("线程数和 GPU 编号不能为负数");
    if (cfg.classNames.empty() ||
        cfg.classNames.size() > static_cast<size_t>(std::numeric_limits<int>::max() - 5) ||
        std::any_of(cfg.classNames.begin(), cfg.classNames.end(),
                    [](const auto& name) { return name.empty(); }))
        throw std::invalid_argument("请按类别 ID 提供非空类别名");
}

// CPU 为默认执行器。显式请求 CUDA 时先验证运行库，避免误把纯 CPU 推理当成 GPU 推理。
Ort::SessionOptions makeOptions(const DetectorConfig& cfg)
{
    Ort::SessionOptions options;
    options.SetIntraOpNumThreads(cfg.intraOpNumThreads);
    options.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
    if (cfg.provider == ExecutionProvider::CUDA) {
        const auto providers = Ort::GetAvailableProviders();
        if (std::find(providers.begin(), providers.end(), "CUDAExecutionProvider") == providers.end())
            throw std::runtime_error("当前 ONNX Runtime 不包含 CUDA 执行器");
        OrtCUDAProviderOptions cuda{};
        cuda.device_id = cfg.cudaDeviceId;
        options.AppendExecutionProvider_CUDA(cuda);
    }
    return options;
}

// TypeInfo 持有形状元数据的所有权，必须在其析构前复制维度。
Shape floatShape(const Ort::TypeInfo& type)
{
    if (type.GetONNXType() != ONNX_TYPE_TENSOR)
        throw std::invalid_argument("模型输入输出必须是张量");
    const auto info = type.GetTensorTypeAndShapeInfo();
    if (info.GetElementType() != ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT)
        throw std::invalid_argument("仅支持 FP32 输入输出，请检查导出精度");
    return info.GetShape();
}

cv::Size inputSize(const Shape& shape, cv::Size fallback)
{
    if (shape.size() != 4 || (shape[0] != 1 && shape[0] != -1) ||
        (shape[1] != 3 && shape[1] != -1))
        throw std::invalid_argument("输入维度应为 NCHW [1,3,H,W]");
    const auto dimension = [](int64_t value, int dynamic) {
        if (value == -1) value = dynamic;
        if (value <= 0 || value > std::numeric_limits<int>::max())
            throw std::invalid_argument("输入宽高非法，请设置有效的动态尺寸");
        return static_cast<int>(value);
    };
    return {dimension(shape[3], fallback.width), dimension(shape[2], fallback.height)};
}

// 加载时允许动态维度，Run 后按实际形状再次检查，避免错用索引跨越张量边界。
void checkOutput(const Shape& shape, const DetectorConfig& cfg, bool dynamic)
{
    const bool first = cfg.format == YoloFormat::V8;
    const auto features = static_cast<int64_t>(cfg.classNames.size()) +
                          (cfg.format == YoloFormat::V5 ? 5 : 4);
    const auto matches = [dynamic](int64_t value, int64_t expected) {
        return value == expected || (dynamic && value == -1);
    };
    if (shape.size() != 3 || !matches(shape[0], 1) ||
        !matches(shape[first ? 1 : 2], features) ||
        shape[first ? 2 : 1] < (dynamic ? -1 : 0))
        throw std::invalid_argument("输出维度与 YOLO 格式或类别数不符，需要单批次三维原始检测头");
}

struct Letterbox {
    int left, top;
    double scaleX, scaleY;
};

// 输入只读 BGR，输出写入会话复用的连续 CHW 缓冲区。奇数补边多出的像素放在右侧或下方。
// 返回实际缩放比例和左上偏移，抵消缩放尺寸取整带来的坐标偏差。
Letterbox preprocess(const cv::Mat& image, cv::Mat& canvas, std::vector<float>& chw)
{
    const double gain = std::min(double(canvas.cols) / image.cols, double(canvas.rows) / image.rows);
    const int w = std::clamp(int(std::round(image.cols * gain)), 1, canvas.cols);
    const int h = std::clamp(int(std::round(image.rows * gain)), 1, canvas.rows);
    const int left = (canvas.cols - w) / 2, top = (canvas.rows - h) / 2;
    canvas.setTo(cv::Scalar::all(114));
    cv::Mat roi = canvas(cv::Rect(left, top, w, h));
    cv::resize(image, roi, roi.size(), 0, 0, cv::INTER_LINEAR);

    // 一次扫描完成 BGR → RGB、/255 和交错 HWC → 三个连续通道平面。
    const size_t plane = canvas.total();
    for (int y = 0; y < canvas.rows; ++y) {
        const auto* row = canvas.ptr<cv::Vec3b>(y);
        auto* red = chw.data() + size_t(y) * canvas.cols;
        auto* green = red + plane;
        auto* blue = green + plane;
        for (int x = 0; x < canvas.cols; ++x) {
            red[x] = row[x][2] / 255.f;
            green[x] = row[x][1] / 255.f;
            blue[x] = row[x][0] / 255.f;
        }
    }
    return {left, top, double(w) / image.cols, double(h) / image.rows};
}

struct Candidate {
    int id;
    float score;
    cv::Rect2d box;
};

// 用浮点边界计算交并比，避免窄划痕在取整后出现错误重叠。
double iou(const cv::Rect2d& a, const cv::Rect2d& b)
{
    const double w = std::max(0., std::min(a.x + a.width, b.x + b.width) - std::max(a.x, b.x));
    const double h = std::max(0., std::min(a.y + a.height, b.y + b.height) - std::max(a.y, b.y));
    const double intersection = w * h;
    const double total = a.area() + b.area() - intersection;
    return total > 0 ? intersection / total : 0.;
}

// 按分数从高到低贪心保留。只抑制同一类别中 IoU 严格超过阈值的候选框。
std::vector<DetectionResult> suppress(std::vector<Candidate>& candidates, const DetectorConfig& cfg)
{
    std::stable_sort(candidates.begin(), candidates.end(),
                     [](const auto& a, const auto& b) { return a.score > b.score; });
    std::vector<bool> removed(candidates.size());
    std::vector<DetectionResult> results;
    for (size_t i = 0; i < candidates.size(); ++i) {
        if (removed[i]) continue;
        const auto& keep = candidates[i];
        // 最后才取整，向外覆盖亚像素缺陷，输出半开区间的整数矩形。
        const auto& b = keep.box;
        const int x = int(std::floor(b.x)), y = int(std::floor(b.y));
        const int right = int(std::ceil(b.x + b.width)), bottom = int(std::ceil(b.y + b.height));
        results.push_back({keep.id, cfg.classNames[keep.id], keep.score, {x, y, right - x, bottom - y}});
        for (size_t j = i + 1; j < candidates.size(); ++j) {
            if (!removed[j] && candidates[j].id == keep.id &&
                iou(b, candidates[j].box) > cfg.nmsThreshold)
                removed[j] = true;
        }
    }
    return results;
}

// 仅读取输出张量，不做整张矩阵转置。每个候选框选分数最高的类别，输入已经是概率。
std::vector<DetectionResult> decode(const Ort::Value& output, const DetectorConfig& cfg,
                                    const Letterbox& map, cv::Size source)
{
    const auto shape = output.GetTensorTypeAndShapeInfo().GetShape();
    checkOutput(shape, cfg, false);
    const bool first = cfg.format == YoloFormat::V8;
    const bool hasObjectness = cfg.format == YoloFormat::V5;
    const size_t count = static_cast<size_t>(shape[first ? 2 : 1]);
    const size_t stride = static_cast<size_t>(shape[first ? 1 : 2]);
    const float* data = output.GetTensorData<float>();
    std::vector<Candidate> candidates;
    for (size_t i = 0; i < count; ++i) {
        const auto at = [&](size_t k) { return data[first ? k * count + i : i * stride + k]; };
        const float objectness = hasObjectness ? at(4) : 1.f;
        if (!(objectness >= cfg.confidenceThreshold && objectness <= 1.f)) continue;
        const size_t start = hasObjectness ? 5 : 4;
        int id = -1;
        float best = -1.f;
        for (size_t k = start; k < stride; ++k) {
            const float probability = at(k);
            if (probability >= 0 && probability <= 1 && probability > best) {
                best = probability;
                id = static_cast<int>(k - start);
            }
        }
        const float score = objectness * best;
        if (id < 0 || score < cfg.confidenceThreshold) continue;

        // cx,cy,w,h 以模型输入像素计。先去掉补边，再逆缩放，裁剪到原图有效区域。
        const double cx = at(0), cy = at(1), w = at(2), h = at(3);
        if (!std::isfinite(cx) || !std::isfinite(cy) || !std::isfinite(w) ||
            !std::isfinite(h) || w <= 0 || h <= 0) continue;
        const double x1 = std::max(0., (cx - w / 2 - map.left) / map.scaleX);
        const double y1 = std::max(0., (cy - h / 2 - map.top) / map.scaleY);
        const double x2 = std::min(double(source.width), (cx + w / 2 - map.left) / map.scaleX);
        const double y2 = std::min(double(source.height), (cy + h / 2 - map.top) / map.scaleY);
        if (x2 > x1 && y2 > y1)
            candidates.push_back({id, score, {x1, y1, x2 - x1, y2 - y1}});
    }
    return suppress(candidates, cfg);
}
} // namespace

// 成员按声明的逆序析构，确保会话先于环境释放。名称复制到字符串，避免悬空指针。
struct DefectDetector::Impl {
    DetectorConfig config;
    Ort::Env env{ORT_LOGGING_LEVEL_WARNING, "DefectDetector"};
    Ort::Session session;
    Ort::MemoryInfo memory = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
    std::string inputName, outputName;
    cv::Mat canvas;
    std::vector<float> chw;

    Impl(const std::filesystem::path& path, const DetectorConfig& cfg)
        : config(cfg), session(env, path.c_str(), makeOptions(cfg))
    {
        if (session.GetInputCount() != 1 || session.GetOutputCount() != 1)
            throw std::invalid_argument("仅支持单输入单输出的 YOLO 检测模型");
        const auto size = inputSize(floatShape(session.GetInputTypeInfo(0)), cfg.dynamicInputSize);
        checkOutput(floatShape(session.GetOutputTypeInfo(0)), cfg, true);
        Ort::AllocatorWithDefaultOptions allocator;
        inputName = session.GetInputNameAllocated(0, allocator).get();
        outputName = session.GetOutputNameAllocated(0, allocator).get();
        if (size_t(size.width) > chw.max_size() / 3 / size.height)
            throw std::length_error("模型输入尺寸过大");
        chw.resize(size_t(size.width) * size.height * 3);
        canvas.create(size, CV_8UC3);
    }
};

DefectDetector::DefectDetector() = default;
DefectDetector::~DefectDetector() = default;

void DefectDetector::loadModel(const std::filesystem::path& path, const DetectorConfig& config)
{
    checkConfig(config);
    std::error_code error;
    if (!std::filesystem::is_regular_file(path, error))
        throw std::invalid_argument("模型文件不存在或不可访问");
    impl_ = std::make_unique<Impl>(path, config);
}

void DefectDetector::setConfidenceThreshold(float threshold)
{
    if (!impl_) throw std::logic_error("尚未加载模型");
    if (!(threshold >= 0 && threshold <= 1)) throw std::invalid_argument("阈值超出范围");
    impl_->config.confidenceThreshold = threshold;
}

std::vector<DetectionResult> DefectDetector::detect(const cv::Mat& bgr, InferenceMetrics& metrics)
{
    metrics = {};
    if (!impl_) throw std::logic_error("尚未加载模型");
    checkImage(bgr);
    auto& engine = *impl_;
    const auto begin = Clock::now();
    const auto map = preprocess(bgr, engine.canvas, engine.chw);
    const std::array<int64_t, 4> shape{1, 3, engine.canvas.rows, engine.canvas.cols};
    // CreateTensor 借用 chw 内存，整个同步 Run 期间不能扩容或覆盖。输出由 Ort::Value 自动释放。
    auto tensor = Ort::Value::CreateTensor<float>(engine.memory, engine.chw.data(), engine.chw.size(),
                                                  shape.data(), shape.size());
    const char* input = engine.inputName.c_str();
    const char* output = engine.outputName.c_str();
    const auto prepared = Clock::now();
    auto values = engine.session.Run(Ort::RunOptions{nullptr}, &input, &tensor, 1, &output, 1);
    const auto inferred = Clock::now();
    auto result = decode(values.at(0), engine.config, map, bgr.size());
    const auto end = Clock::now();
    metrics = {milliseconds(begin, prepared), milliseconds(prepared, inferred), milliseconds(inferred, end)};
    return result;
}

std::vector<DetectionResult> DefectDetector::applyNms(std::vector<DetectionResult> candidates,
                                                      float iouThreshold)
{
    if (!(iouThreshold >= 0.f && iouThreshold <= 1.f))
        throw std::invalid_argument("NMS 阈值必须在 [0,1] 内");
    if (candidates.empty()) return {};

    std::stable_sort(candidates.begin(), candidates.end(),
                     [](const auto& a, const auto& b) { return a.confidence > b.confidence; });
    std::vector<bool> removed(candidates.size(), false);
    std::vector<DetectionResult> kept;
    kept.reserve(candidates.size());
    for (size_t i = 0; i < candidates.size(); ++i) {
        if (removed[i]) continue;
        const auto& current = candidates[i];
        if (current.box.width <= 0 || current.box.height <= 0) continue;
        kept.push_back(current);
        const cv::Rect2d boxA(current.box);
        for (size_t j = i + 1; j < candidates.size(); ++j) {
            if (!removed[j] && candidates[j].classId == current.classId &&
                candidates[j].box.width > 0 && candidates[j].box.height > 0 &&
                iou(boxA, cv::Rect2d(candidates[j].box)) > iouThreshold) {
                removed[j] = true;
            }
        }
    }
    return kept;
}

void DefectDetector::drawDetections(cv::Mat& bgr, const std::vector<DetectionResult>& results)
{
    checkImage(bgr);
    const cv::Rect bounds(0, 0, bgr.cols, bgr.rows);
    const cv::Scalar color(0, 170, 255);
    // 先绘全部框，避免后绘制的边框划过已有文字。
    for (const auto& item : results) {
        const auto box = item.box & bounds;
        if (!box.empty()) cv::rectangle(bgr, box, color, 2);
    }
    std::map<std::pair<int, int>, int> labelsAt;
    for (const auto& item : results) {
        const auto box = item.box & bounds;
        if (box.empty()) continue;
        // Hershey 字体适合 ASCII 类名。同一左上角的标签逐行排布，上方放不下时转到框内。
        const std::string label = item.className + cv::format(" %.1f%%", 100. * item.confidence);
        int baseline = 0;
        const auto size = cv::getTextSize(label, cv::FONT_HERSHEY_SIMPLEX, 0.5, 1, &baseline);
        const int width = size.width + 6, height = size.height + baseline + 6;
        const int x = std::min(box.x, std::max(0, bgr.cols - width));
        const int index = labelsAt[{box.x, box.y}]++;
        const int above = box.y / height;
        const int y = index < above ? box.y - (index + 1) * height
            : std::min(box.y + (index - above) * height, std::max(0, bgr.rows - height));
        cv::rectangle(bgr, cv::Rect(x, y, width, height) & bounds, color, cv::FILLED);
        cv::putText(bgr, label, {x + 3, y + 3 + size.height}, cv::FONT_HERSHEY_SIMPLEX,
                    0.5, cv::Scalar::all(0), 1, cv::LINE_AA);
    }
}
