#include "LiveInspection.h"
#include "DefectService.h"
#include "ModuleServices.h"
#include "dao/DBManager.h"
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUuid>
#include <opencv2/imgcodecs.hpp>
#include <opencv2/videoio.hpp>
#include <stdexcept>

namespace {
cv::Mat readImage(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) throw std::runtime_error("无法读取图片");
    auto bytes = file.readAll();
    return cv::imdecode(cv::Mat(1,bytes.size(),CV_8U,bytes.data()),cv::IMREAD_COLOR);
}

// 相机和合成样件没有原始路径。保留未画框的原图，复核时可叠加数据库中的坐标。
QString archive(const cv::Mat& bgr)
{
    const auto dir = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)
                     + "/captures/" + QDate::currentDate().toString("yyyyMMdd");
    if (!QDir().mkpath(dir)) throw std::runtime_error("无法创建采集目录");
    const auto path = dir + "/" + QUuid::createUuid().toString(QUuid::WithoutBraces) + ".png";
    QSaveFile file(path);
    std::vector<uchar> png;
    if (!cv::imencode(".png",bgr,png) || !file.open(QIODevice::WriteOnly) ||
        file.write(reinterpret_cast<const char*>(png.data()),qint64(png.size()))!=qint64(png.size()) ||
        !file.commit()) throw std::runtime_error("保存采集图像失败");
    return path;
}
}

LiveInspection::LiveInspection(LiveConfig config, Preview preview, QObject* parent)
    : QThread(parent), config_(std::move(config)), preview_(std::move(preview)) {}

void LiveInspection::run()
{
    try { inspect(); }
    catch (const std::exception& e) { error_ = QString::fromUtf8(e.what()); }
    catch (...) { error_ = "检测线程异常"; }
    DBManager::instance().closeCurrentThread();
}

void LiveInspection::inspect()
{
    DefectDetector engine;
    engine.loadModel(std::filesystem::u8path(config_.model.toStdString()),config_.detector);
    cv::VideoCapture camera;
    QStringList files;
    if (config_.source==LiveConfig::Camera && !camera.open(0))
        throw std::runtime_error("相机 0 打开失败，请检查连接或访问权限");
    if (config_.source==LiveConfig::Folder) {
        QDir dir(config_.folder);
        for (const auto& f:dir.entryList({"*.png","*.jpg","*.jpeg","*.bmp","*.tif","*.tiff"},QDir::Files,QDir::Name))
            files.append(dir.absoluteFilePath(f));
        if (files.isEmpty()) throw std::runtime_error("文件夹中没有可用图片");
    }
    Id sequence = 0;
    std::unique_ptr<DefectService> service;
    if (config_.writer) {
        sequence = TaskService().nextSample(*config_.writer,config_.task);
        service = std::make_unique<DefectService>();
    }
    int count=0, rejected=0, previousCount=0;
    double fps=0;
    QElapsedTimer clock;
    clock.start();
    qint64 previousMs=0;
    // 样件只有两种状态，每种只存一次原图，避免重复占用磁盘。
    QString samplePaths[2];
    while (!isInterruptionRequested()) {
        const auto start = clock.elapsed();
        const bool scratched = count%60 < 12;
        LiveFrame frame;
        QString path;
        if (config_.source==LiveConfig::Sample) frame.bgr=config_.sample(scratched);
        else if (config_.source==LiveConfig::Folder) {
            if (count>=files.size()) break;
            path=files[count];
            frame.fileName=QFileInfo(path).fileName();
            frame.totalFiles=files.size();
            frame.bgr=readImage(path);
        } else camera.read(frame.bgr);
        if (frame.bgr.empty()) throw std::runtime_error("采集失败或图像损坏");
        const auto now=QDateTime::currentDateTimeUtc();
        engine.setConfidenceThreshold(float(threshold_.load())/100.f);
        frame.results=engine.detect(frame.bgr,frame.times);
        if (service) {
            if (config_.source==LiveConfig::Sample) {
                auto& stored=samplePaths[int(scratched)];
                if (stored.isEmpty()) stored=archive(frame.bgr);
                path=stored;
            }
            if (path.isEmpty()) path=archive(frame.bgr);
            DefectInput input{config_.task,sequence++,path,now,frame.times.inferenceMs,frame.results};
            // 在采集线程等待写入确认，让慢磁盘自然降低帧率并及时上报错误。
            service->saveAsync(*config_.writer,std::move(input)).get();
        }
        frame.count=++count;
        if (!frame.results.empty()) ++rejected;
        frame.rejected=rejected;
        const auto elapsed=clock.elapsed();
        if (elapsed-previousMs>=500 || (previousCount==0 && count>1)) {
            fps=1000.0*(count-previousCount)/(elapsed-previousMs+1);
            if (elapsed-previousMs>=500) { previousMs=elapsed; previousCount=count; }
        }
        frame.fps=fps;
        // 最多挂起一个预览。跳过重绘不改变统计和入库，文件夹最后一张等待前一帧消费。
        if (count==files.size())
            while (pending_.load() && !isInterruptionRequested()) msleep(2);
        if (!pending_.exchange(true)) preview_(std::move(frame));
        if (config_.source!=LiveConfig::Camera) {
            const auto period = config_.source==LiveConfig::Sample ? 67 : 100;
            while (!isInterruptionRequested() && clock.elapsed()-start<period) msleep(2);
        }
    }
}
