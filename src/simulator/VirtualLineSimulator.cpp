#include "VirtualLineSimulator.h"
#include "BenchmarkReport.h"
#include <QDir>
#include <QFile>
#include <QSet>
#include <QTemporaryDir>
#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>
#include <chrono>
#include <climits>
#include <cmath>
#include <deque>
#include <exception>
#include <stdexcept>

namespace {
using Clock = std::chrono::steady_clock;
using namespace line_detail;

struct Frame {
    size_t index;
    cv::Mat pixels;
    Clock::time_point arrival;
};

double ms(Clock::time_point start, Clock::time_point end)
{
    return std::chrono::duration<double, std::milli>(end - start).count();
}

void validate(const Disturbance& d)
{
    if (!std::isfinite(d.noiseSigma) || d.noiseSigma < 0 ||
        !std::isfinite(d.contrast) || d.contrast < 0 || !std::isfinite(d.brightness) ||
        d.blurLength < 1 || d.blurLength % 2 == 0)
        throw std::invalid_argument("噪声和对比度应为非负数，运动模糊核必须为正奇数");
}

// 固定按相对文件名排序，所有工况使用同一个列表。每次仅读取一帧，Qt 负责 Unicode 路径。
QStringList enumerate(const BenchmarkPlan& plan)
{
    if (plan.runs.empty() || plan.capacity < 1 || plan.repeats < 1 || plan.warmup < 0 ||
        plan.dataset.isEmpty() || plan.output.isEmpty() || plan.seed < 0)
        throw std::invalid_argument("请检查测试目录、工况、队列容量和重复次数");
    QSet<QString> names;
    for (const auto& run : plan.runs) {
        if (run.name.isEmpty() || names.contains(run.name) || run.fps < 0)
            throw std::invalid_argument("工况名必须非空且唯一，帧率不能为负");
        names.insert(run.name);
        validate(run.disturbance);
    }
    const QStringList filters{"*.jpg","*.jpeg","*.png","*.bmp","*.tif","*.tiff","*.webp"};
    const auto images = QDir(plan.dataset).entryList(filters, QDir::Files, QDir::Name);
    if (images.isEmpty()) throw std::invalid_argument("测试集不存在或没有可读取的图片");
    return images;
}

cv::Mat readImage(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() <= 0 || file.size() > INT_MAX)
        throw std::runtime_error(("无法读取图像: " + path).toStdString());
    auto data = file.readAll();
    if (data.size() != file.size()) throw std::runtime_error("图像读取不完整");
    const cv::Mat bytes(1, int(data.size()), CV_8U, data.data());
    auto image = cv::imdecode(bytes, cv::IMREAD_COLOR);
    if (image.empty()) throw std::runtime_error(("图像解码失败: " + path).toStdString());
    return image;
}
} // namespace

cv::Mat applyDisturbance(const cv::Mat& bgr, const Disturbance& d, uint64_t seed)
{
    validate(d);
    if (bgr.empty() || bgr.dims != 2 || bgr.type() != CV_8UC3)
        throw std::invalid_argument("扰动输入必须为非空 BGR 图像");
    // 先模拟传送带水平方向的曝光积分，再调光，最后叠加传感器噪声。
    cv::Mat work;
    if (d.blurLength > 1)
        cv::blur(bgr, work, cv::Size(d.blurLength, 1), cv::Point(-1, -1), cv::BORDER_REPLICATE);
    else
        work = bgr;
    cv::Mat result;
    if (d.noiseSigma == 0) {
        work.convertTo(result, CV_8U, d.contrast, d.brightness);
    } else {
        // 在浮点域保留负噪声，最后统一饱和转换，避免无符号运算产生单向增亮。
        cv::Mat values, noise(work.size(), CV_32FC3);
        work.convertTo(values, CV_32F, d.contrast, d.brightness);
        cv::RNG rng(seed);
        rng.fill(noise, cv::RNG::NORMAL, cv::Scalar::all(0), cv::Scalar::all(d.noiseSigma));
        cv::add(values, noise, values);
        values.convertTo(result, CV_8U);
    }
    return result;
}

VirtualLineSimulator::VirtualLineSimulator(BenchmarkPlan plan, QObject* parent)
    : QThread(parent), plan_(std::move(plan)) {}

VirtualLineSimulator::~VirtualLineSimulator()
{
    cancel();
    wait();
}

void VirtualLineSimulator::cancel()
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stopped_ = true;
    }
    changed_.notify_all();
}

void VirtualLineSimulator::run()
{
    try {
        const auto images = enumerate(plan_);
        const QDir root(plan_.dataset);
        if (!QDir().mkpath(plan_.output)) throw std::runtime_error("无法创建输出目录");
        QTemporaryDir folder(QDir(plan_.output).filePath("benchmark-XXXXXX"));
        if (!folder.isValid()) throw std::runtime_error("无法创建独立报告目录");
        BenchmarkReport report(folder.path());
        std::vector<RunSummary> completed;
        for (const auto& job : plan_.runs) {
            if (stopped_) return;
            // 引擎只在当前消费线程创建和使用，加载与预热不计入压测。
            DefectDetector detector;
            detector.loadModel(std::filesystem::u8path(job.model.toStdString()), job.detector);
            if (plan_.warmup > 0) {
                const auto image = readImage(root.filePath(images.front()));
                InferenceMetrics ignored;
                for (int i = 0; i < plan_.warmup && !stopped_; ++i) detector.detect(image, ignored);
            }
            if (stopped_) return;
            std::vector<FrameStats> frames;
            if (size_t(images.size()) > frames.max_size() / size_t(plan_.repeats))
                throw std::length_error("压测帧数过大");
            frames.resize(size_t(images.size()) * size_t(plan_.repeats));
            std::deque<Frame> queue;
            bool done = false;
            std::exception_ptr producerError;
            Clock::time_point begin;

            // 生产者独占读图与扰动。仅提交和取走 cv::Mat 时加锁，图像数据通过移动交接。
            auto produce = [&] {
                try {
                    begin = Clock::now();
                    const auto period = std::chrono::duration_cast<Clock::duration>(
                        std::chrono::duration<double>(job.fps ? 1.0 / job.fps : 0.0));
                    auto deadline = begin + period;
                    for (size_t i = 0; i < frames.size() && !stopped_; ++i) {
                        const auto capture = Clock::now();
                        const auto& name = images.at(qsizetype(i % size_t(images.size())));
                        auto pixels = applyDisturbance(readImage(root.filePath(name)),
                                                       job.disturbance, uint64_t(plan_.seed) + i + 1);
                        auto& row = frames[i];
                        row.captureMs = ms(capture, Clock::now());
                        std::unique_lock<std::mutex> lock(mutex_);
                        if (job.fps > 0) {
                            changed_.wait_until(lock, deadline, [&]{ return stopped_.load(); });
                        } else {
                            changed_.wait(lock, [&]{ return stopped_ || queue.size() < size_t(plan_.capacity); });
                        }
                        if (stopped_) break;
                        const auto arrival = Clock::now();
                        row.arrivalMs = ms(begin, arrival);
                        // 避免相机端偶发卡顿后积累多个过期节拍并集中补发。
                        deadline = arrival - deadline >= period ? arrival + period : deadline + period;
                        if (queue.size() < size_t(plan_.capacity))
                            queue.push_back({i, std::move(pixels), arrival});
                        // 实时模式满队列丢弃新帧，其 boxes 保持 -1，仍导出采集时间及队列深度。
                        row.depth = int(queue.size());
                        lock.unlock();
                        changed_.notify_one();
                    }
                } catch (...) {
                    producerError = std::current_exception();
                }
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    done = true;
                }
                changed_.notify_all();
            };

            std::unique_ptr<QThread> camera(QThread::create(produce));
            camera->start();
            try {
                while (!stopped_) {
                    std::unique_lock<std::mutex> lock(mutex_);
                    changed_.wait(lock, [&]{ return stopped_ || done || !queue.empty(); });
                    if (stopped_ || queue.empty()) break;
                    Frame frame = std::move(queue.front());
                    queue.pop_front();
                    lock.unlock();
                    changed_.notify_one();
                    auto& row = frames[frame.index];
                    row.queueMs = ms(frame.arrival, Clock::now());
                    const auto detections = detector.detect(frame.pixels, row.detection);
                    row.latencyMs = ms(frame.arrival, Clock::now());
                    row.boxes = int(detections.size());
                }
            } catch (...) {
                // 消费失败时先唤醒可能阻塞的生产者，防止局部变量在相机线程退出前析构。
                cancel();
                camera->wait();
                throw;
            }
            camera->wait();
            if (producerError) std::rethrow_exception(producerError);
            if (stopped_) return;
            const double elapsed = ms(begin, Clock::now());
            completed.push_back(report.append(plan_, job, images, frames, elapsed));
        }
        // 整套工况成功才保留报告，取消或异常时临时目录自动清理。
        folder.setAutoRemove(false);
        directory_ = folder.path();
        results_ = std::move(completed);
    } catch (const std::exception& e) {
        error_ = QString::fromUtf8(e.what());
    } catch (...) {
        error_ = "模拟器发生未知异常";
    }
}
