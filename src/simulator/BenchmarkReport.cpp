#include "BenchmarkReport.h"
#include <QTextStream>
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace line_detail {
namespace {
// 路径与工况名可能含逗号、双引号和中文，统一使用 UTF-8、双引号转义。
QString quote(QString s)
{
    if (!s.isEmpty() && QString("=+-@").contains(s.front())) s.prepend('\'');
    return "\"" + s.replace("\"", "\"\"") + "\"";
}

void openCsv(QFile& file, const QByteArray& header)
{
    if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly) ||
        file.write(header) != header.size())
        throw std::runtime_error("无法创建 CSV 报告");
}
} // namespace

BenchmarkReport::BenchmarkReport(const QString& directory)
    : frames_(directory + "/frames.csv"), summary_(directory + "/summary.csv")
{
    openCsv(frames_, "run,sequence,image,status,arrival_ms,capture_ms,queue_depth,queue_ms,"
                     "preprocess_ms,inference_ms,postprocess_ms,latency_ms,boxes,paired_box_delta\n");
    openCsv(summary_, "run,model,format,dynamic_width,dynamic_height,threads,target_fps,capacity,repeats,warmup,seed,noise_sigma,"
                      "contrast,brightness,blur_length,confidence,nms,offered,processed,dropped,"
                      "drop_rate,peak_queue,elapsed_ms,offered_fps,throughput_fps,mean_ms,p95_ms,"
                      "boxes,positive_frames,paired_frames,paired_box_delta\n");
}

// 在计时区间外按采集顺序写出数据。P95 使用最近秩，延迟样本仅来自真正处理的帧。
RunSummary BenchmarkReport::append(const BenchmarkPlan& plan, const BenchmarkRun& run,
                                   const QStringList& images, const std::vector<FrameStats>& frames,
                                   double elapsedMs)
{
    RunSummary result;
    result.name = run.name;
    result.elapsedMs = elapsedMs;
    std::vector<double> latency;
    const bool first = baseline_.empty();
    if (first) baseline_.resize(frames.size());
    QTextStream out(&frames_);
    out.setCodec("UTF-8");
    out.setRealNumberPrecision(12);
    for (size_t i = 0; i < frames.size(); ++i) {
        const auto& f = frames[i];
        if (first) baseline_[i] = f.boxes;
        result.peakQueue = std::max(result.peakQueue, qint64(f.depth));
        out << quote(run.name) << ',' << quint64(i + 1) << ','
            << quote(images.at(int(i % size_t(images.size())))) << ','
            << (f.boxes < 0 ? "dropped" : "processed") << ','
            << f.arrivalMs << ',' << f.captureMs << ',' << f.depth << ',';
        if (f.boxes < 0) {
            ++result.dropped;
            out << ",,,,,,\n";
            continue;
        }
        ++result.processed;
        result.boxes += f.boxes;
        result.positiveFrames += (f.boxes > 0);
        result.meanMs += f.latencyMs;
        latency.push_back(f.latencyMs);
        out << f.queueMs << ',' << f.detection.preprocessMs << ',' << f.detection.inferenceMs
            << ',' << f.detection.postprocessMs << ',' << f.latencyMs << ',' << f.boxes << ',';
        if (baseline_[i] >= 0) {
            ++result.paired;
            result.boxDelta += f.boxes - baseline_[i];
            out << f.boxes - baseline_[i];
        }
        out << '\n';
    }
    if (latency.empty()) throw std::runtime_error("本轮没有成功处理的帧");
    result.meanMs /= double(result.processed);
    const size_t rank = size_t(std::ceil(0.95 * double(latency.size()))) - 1;
    std::nth_element(latency.begin(), latency.begin() + rank, latency.end());
    result.p95Ms = latency[rank];
    result.dropRate = double(result.dropped) / double(frames.size());
    result.fps = 1000.0 * double(result.processed) / elapsedMs;
    result.offeredFps = 1000.0 * double(frames.size()) / frames.back().arrivalMs;
    const auto& d = run.disturbance;
    QTextStream row(&summary_);
    row.setCodec("UTF-8");
    row.setRealNumberPrecision(12);
    const auto format = run.detector.format == YoloFormat::V8 ? "v8" :
                        run.detector.format == YoloFormat::V5 ? "v5" : "v8_rows";
    row << quote(run.name) << ',' << quote(run.model) << ',' << format
        << ',' << run.detector.dynamicInputSize.width << ',' << run.detector.dynamicInputSize.height
        << ',' << run.detector.intraOpNumThreads
        << ',' << run.fps << ',' << plan.capacity << ',' << plan.repeats << ',' << plan.warmup
        << ',' << plan.seed << ',' << d.noiseSigma << ',' << d.contrast << ',' << d.brightness
        << ',' << d.blurLength << ',' << QString::number(run.detector.confidenceThreshold, 'g', 7) << ','
        << QString::number(run.detector.nmsThreshold, 'g', 7) << ',' << quint64(frames.size()) << ',' << result.processed
        << ',' << result.dropped << ',' << result.dropRate << ',' << result.peakQueue << ','
        << result.elapsedMs << ',' << result.offeredFps << ',' << result.fps << ',' << result.meanMs
        << ',' << result.p95Ms << ',' << result.boxes << ',' << result.positiveFrames << ','
        << result.paired << ',' << result.boxDelta << '\n';
    out.flush();
    row.flush();
    if (out.status() != QTextStream::Ok || row.status() != QTextStream::Ok ||
        !frames_.flush() || !summary_.flush())
        throw std::runtime_error("CSV 写入失败，请检查磁盘空间");
    return result;
}
} // namespace line_detail
