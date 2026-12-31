#include "simulator/VirtualLineSimulator.h"
#include <QCoreApplication>
#include <QDir>
#include <QSaveFile>
#include <QTextStream>
#include <opencv2/imgcodecs.hpp>
#include <iostream>
#include <stdexcept>

// 精度评估独立于计时实验。全量重放同一批图像，保留低分候选，以便离线扫描 PR 曲线。
// 每帧先写一行 class=-1 的清单，确保零检出也会计入漏检，缺帧能被识别。
int main(int argc, char** argv) try
{
    QCoreApplication app(argc,argv);
    if (argc!=3) throw std::invalid_argument("predict_neu examples/neu.json predictions.tsv");
    const auto plan=loadBenchmarkPlan(app.arguments()[1]);
    QDir dir(plan.dataset);
    const auto files=dir.entryList({"*.jpg"},QDir::Files,QDir::Name);
    if (files.size()!=360) throw std::invalid_argument("需要完整的 NEU-DET validation 分区");
    QSaveFile file(app.arguments()[2]);
    if (!file.open(QIODevice::WriteOnly)) throw std::runtime_error("无法写入预测文件");
    QTextStream out(&file);
    out.setCodec("UTF-8");
    out.setRealNumberPrecision(9);
    out << "run\timage\tclass\tscore\tx1\ty1\tx2\ty2\n";
    for (const auto& run:plan.runs) {
        if (run.fps || run.detector.intraOpNumThreads!=4) continue;
        auto config=run.detector;
        config.confidenceThreshold=0.001f;
        DefectDetector detector;
        detector.loadModel(std::filesystem::u8path(run.model.toStdString()),config);
        for (int i=0;i<files.size();++i) {
            QFile image(dir.filePath(files[i]));
            if (!image.open(QIODevice::ReadOnly)) throw std::runtime_error("图片不可读");
            auto bytes=image.readAll();
            auto pixels=cv::imdecode(cv::Mat(1,bytes.size(),CV_8U,bytes.data()),cv::IMREAD_COLOR);
            InferenceMetrics times;
            const auto results=detector.detect(applyDisturbance(pixels,run.disturbance,
                uint64_t(plan.seed)+i+1),times);
            const QString prefix=run.name+"\t"+files[i]+"\t";
            out << prefix << "-1\t0\t0\t0\t0\t0\n";
            for (const auto& r:results)
                out << prefix << r.classId << '\t' << r.confidence << '\t'
                    << r.box.x << '\t' << r.box.y << '\t' << r.box.br().x << '\t' << r.box.br().y << "\n";
        }
        std::cout << run.name.toStdString() << " " << files.size() << " images\n" << std::flush;
    }
    out.flush();
    if (out.status()!=QTextStream::Ok || !file.commit()) throw std::runtime_error("写入预测文件失败");
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
