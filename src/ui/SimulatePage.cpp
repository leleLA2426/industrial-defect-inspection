#include "SimulatePage.h"
#include "SamplePart.h"
#include <QComboBox>
#include <QCoreApplication>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLineEdit>
#include <QPainter>
#include <QPainterPath>
#include <QSaveFile>
#include <QSpinBox>
#include <QStandardItemModel>
#include <QTableView>
#include <QVBoxLayout>
#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>
#include <stdexcept>

namespace {
QString locateAsset(const QString& path)
{
    if (QFileInfo(path).isAbsolute()) return path;
    const auto local = QDir(QCoreApplication::applicationDirPath()).filePath(path);
    return QFileInfo::exists(local) ? local : QFileInfo(path).absoluteFilePath();
}

QImage matToImage(const cv::Mat& bgr)
{
    if (bgr.empty()) return {};
    cv::Mat rgb;
    cv::cvtColor(bgr, rgb, cv::COLOR_BGR2RGB);
    return QImage(rgb.data, rgb.cols, rgb.rows, int(rgb.step), QImage::Format_RGB888).copy();
}

void writePng(const QString& path, const cv::Mat& bgr)
{
    std::vector<uchar> encoded;
    if (!cv::imencode(".png", bgr, encoded))
        throw std::runtime_error("编码内置压测样图失败");
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) ||
        file.write(reinterpret_cast<const char*>(encoded.data()), qint64(encoded.size())) != qint64(encoded.size()) ||
        !file.commit())
        throw std::runtime_error("写入内置压测样图失败");
}

QFrame* simKpi(const QString& title, const QString& color, const char* name, QLabel*& out)
{
    auto* card = ui::frame();
    auto* col = new QVBoxLayout(card);
    col->setContentsMargins(18, 14, 18, 14);
    col->setSpacing(6);
    col->addWidget(ui::label(title, "muted"));
    out = ui::label("—", name);
    out->setStyleSheet("font-size:24px;font-weight:bold;color:" + color);
    col->addWidget(out);
    return card;
}
} // namespace

// 并排对比原始样件与叠加扰动后的图像，便于直观确认噪声、光照和运动模糊强度。
class DisturbanceCanvas final : public QWidget {
public:
    void setImages(QImage clean, QImage disturbed)
    {
        clean_ = std::move(clean);
        disturbed_ = std::move(disturbed);
        update();
    }

private:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
        QPainterPath clip;
        clip.addRoundedRect(rect(), 8, 8);
        p.setClipPath(clip);
        p.fillRect(rect(), QColor("#0d1824"));
        if (clean_.isNull() || disturbed_.isNull()) return;

        const int half = width() / 2;
        const QRect leftBox(8, 8, half - 12, height() - 16);
        const QRect rightBox(half + 4, 8, width() - half - 12, height() - 16);
        auto drawPanel = [&](const QRect& area, const QImage& img, const QString& caption) {
            const QSize scaled = img.size().scaled(area.size(), Qt::KeepAspectRatio);
            QRect dst(QPoint(), scaled);
            dst.moveCenter(area.center());
            p.drawImage(dst, img);
            QRect tag(area.left() + 8, area.top() + 8, 94, 24);
            p.fillRect(tag, QColor(16, 36, 63, 210));
            p.setPen(Qt::white);
            auto f = p.font();
            f.setPixelSize(12);
            f.setBold(true);
            p.setFont(f);
            p.drawText(tag, Qt::AlignCenter, caption);
        };
        drawPanel(leftBox, clean_, "基线原图");
        drawPanel(rightBox, disturbed_, "扰动工况图");
        p.setPen(QPen(QColor("#2a4668"), 1));
        p.drawLine(half, 12, half, height() - 12);
    }

    QImage clean_;
    QImage disturbed_;
};

SimulatePage::SimulatePage(ui::Identity identity)
    : id_(std::move(identity)), modelPath_(locateAsset("models/inspection_sample.onnx"))
{
    auto* root = new QHBoxLayout(this);
    root->setContentsMargins(22, 20, 22, 20);
    root->setSpacing(18);

    // 左侧：工况与扰动参数配置面板
    auto* configCard = ui::frame();
    configCard->setFixedWidth(340);
    auto* config = new QVBoxLayout(configCard);
    config->setContentsMargins(18, 16, 18, 16);
    config->setSpacing(10);
    config->addWidget(ui::label("虚拟工况配置", "section"));

    auto* form = new QFormLayout;
    form->setHorizontalSpacing(10);
    form->setVerticalSpacing(9);
    form->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);

    datasetMode_ = new QComboBox;
    datasetMode_->setObjectName("simDataset");
    datasetMode_->addItems({"内置轴承样图集", "自定义图片目录…"});
    if (ui::steelAvailable()) datasetMode_->addItem("NEU 钢材缺陷集");
    form->addRow(ui::label("测试集", "muted"), datasetMode_);

    modelBtn_ = ui::button("选择模型", "simModel");
    modelBtn_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    form->addRow(ui::label("ONNX 模型", "muted"), modelBtn_);

    auto* fmtRow = new QHBoxLayout;
    format_ = new QComboBox;
    format_->addItems({"YOLOv8", "v8 rows", "YOLOv5"});
    classes_ = new QLineEdit("scratch");
    classes_->setPlaceholderText("类别以逗号分隔");
    fmtRow->addWidget(format_);
    fmtRow->addWidget(classes_, 1);
    form->addRow(ui::label("输出格式", "muted"), fmtRow);

    fps_ = new QSpinBox;
    fps_->setObjectName("simFpsInput");
    fps_->setRange(0, 240);
    fps_->setSingleStep(15);
    fps_->setValue(30);
    fps_->setSpecialValueText("0 (全速无丢帧)");
    fps_->setSuffix(" FPS");
    form->addRow(ui::label("传送带帧率", "muted"), fps_);

    auto* qRow = new QHBoxLayout;
    capacity_ = new QSpinBox;
    capacity_->setRange(1, 64);
    capacity_->setValue(4);
    capacity_->setPrefix("队列 ");
    repeats_ = new QSpinBox;
    repeats_->setObjectName("simRepeats");
    repeats_->setRange(1, 50);
    repeats_->setValue(4);
    repeats_->setPrefix("轮次 ");
    qRow->addWidget(capacity_, 1);
    qRow->addWidget(repeats_, 1);
    form->addRow(ui::label("队列与轮次", "muted"), qRow);

    noise_ = new QDoubleSpinBox;
    noise_->setObjectName("simNoise");
    noise_->setRange(0.0, 60.0);
    noise_->setSingleStep(2.0);
    noise_->setDecimals(1);
    noise_->setValue(8.0);
    form->addRow(ui::label("高斯噪声 σ", "muted"), noise_);

    contrast_ = new QDoubleSpinBox;
    contrast_->setObjectName("simContrast");
    contrast_->setRange(0.3, 2.0);
    contrast_->setSingleStep(0.05);
    contrast_->setDecimals(2);
    contrast_->setValue(1.10);
    form->addRow(ui::label("光照对比度", "muted"), contrast_);

    brightness_ = new QDoubleSpinBox;
    brightness_->setObjectName("simBrightness");
    brightness_->setRange(-80.0, 80.0);
    brightness_->setSingleStep(5.0);
    brightness_->setDecimals(1);
    brightness_->setValue(-10.0);
    form->addRow(ui::label("亮度偏移", "muted"), brightness_);

    blur_ = new QComboBox;
    blur_->setObjectName("simBlur");
    for (int k : {1, 3, 5, 7, 9, 11, 15})
        blur_->addItem(k == 1 ? "关闭 (1 px)" : QString("%1 px 水平模糊").arg(k), k);
    blur_->setCurrentIndex(2); // 默认 5 px 运动模糊
    form->addRow(ui::label("运动模糊", "muted"), blur_);

    config->addLayout(form);

    error_ = ui::label("", "error");
    error_->setWordWrap(true);
    error_->hide();
    config->addWidget(error_);
    config->addStretch();

    auto* btns = new QHBoxLayout;
    startBtn_ = ui::button("运行压测", "simStart");
    startBtn_->setProperty("primary", true);
    cancelBtn_ = ui::button("取消", "simCancel");
    startBtn_->setMinimumHeight(26);
    cancelBtn_->setMinimumHeight(26);
    btns->addWidget(startBtn_, 2);
    btns->addWidget(cancelBtn_, 1);
    config->addLayout(btns);

    exportBtn_ = ui::button("导出汇总 CSV", "simExport");
    exportBtn_->setMinimumHeight(26);
    config->addWidget(exportBtn_);
    root->addWidget(configCard);

    // 右侧：KPI 指标卡 + 扰动效果预览 + 压测汇总表
    auto* right = new QVBoxLayout;
    right->setSpacing(16);

    auto* kpiRow = new QHBoxLayout;
    kpiRow->setSpacing(14);
    kpiRow->addWidget(simKpi("实测吞吐 / FPS", "#172d49", "simFps", kpiFps_), 1);
    kpiRow->addWidget(simKpi("平均耗时 / ms", "#1464de", "simMeanMs", kpiMean_), 1);
    kpiRow->addWidget(simKpi("P95 延迟 / ms", "#008a72", "simP95Ms", kpiP95_), 1);
    kpiRow->addWidget(simKpi("过载丢帧率", "#dc4240", "simDropRate", kpiDrop_), 1);
    right->addLayout(kpiRow);

    auto* previewCard = ui::frame();
    auto* previewBox = new QVBoxLayout(previewCard);
    previewBox->setContentsMargins(18, 14, 18, 16);
    previewBox->setSpacing(10);
    auto* pHead = new QHBoxLayout;
    pHead->addWidget(ui::label("虚拟工况扰动预览", "section"));
    pHead->addStretch();
    status_ = ui::label("待机", "badge");
    pHead->addWidget(status_);
    previewBox->addLayout(pHead);
    preview_ = new DisturbanceCanvas;
    preview_->setMinimumHeight(220);
    previewBox->addWidget(preview_, 1);
    right->addWidget(previewCard, 5);

    auto* tableCard = ui::frame();
    auto* tableBox = new QVBoxLayout(tableCard);
    tableBox->setContentsMargins(18, 14, 18, 16);
    tableBox->setSpacing(10);
    auto* tHead = new QHBoxLayout;
    tHead->addWidget(ui::label("工况压测汇总对比", "section"));
    tHead->addStretch();
    tHead->addWidget(ui::label("首行基线 · 末行当前扰动工况", "muted"));
    tableBox->addLayout(tHead);

    tableModel_ = new QStandardItemModel(0, 9, this);
    tableModel_->setHorizontalHeaderLabels({
        "工况", "已处理帧", "丢帧", "丢帧率", "实测 FPS", "均值 (ms)", "P95 (ms)", "检出框", "框数漂移"
    });
    table_ = new QTableView;
    table_->setObjectName("simTable");
    table_->setModel(tableModel_);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_->setAlternatingRowColors(true);
    table_->verticalHeader()->setVisible(false);
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table_->setMinimumHeight(140);
    tableBox->addWidget(table_, 1);
    right->addWidget(tableCard, 4);

    root->addLayout(right, 1);

    connect(startBtn_, &QPushButton::clicked, this, &SimulatePage::startBenchmark);
    connect(cancelBtn_, &QPushButton::clicked, this, [this] {
        if (!runner_) return;
        runner_->cancel();
        cancelBtn_->setEnabled(false);
        status_->setText("正在取消");
    });
    connect(exportBtn_, &QPushButton::clicked, this, &SimulatePage::exportCsv);
    connect(modelBtn_, &QPushButton::clicked, this, [this] {
        const QString picked = QFileDialog::getOpenFileName(this, "选择 ONNX 模型", {}, "ONNX (*.onnx)");
        if (!picked.isEmpty()) {
            modelPath_ = picked;
            if (QFileInfo(picked).fileName()=="neu-steel.onnx") {
                classes_->setText(ui::steelLabels());
                format_->setCurrentIndex(0);
            }
            updateControls();
        }
    });
    connect(datasetMode_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int index) {
        if (index==0 || index==2) {
            modelPath_=index==2 ? ui::steelPath("models/neu-steel.onnx") : locateAsset("models/inspection_sample.onnx");
            classes_->setText(index==2 ? ui::steelLabels() : "scratch");
            repeats_->setValue(index==2 ? 1 : 4);
            format_->setCurrentIndex(0);
            updateControls();
            updatePreview();
        }
    });
    connect(datasetMode_, QOverload<int>::of(&QComboBox::activated), this, [this](int index) {
        if (index == 1) {
            const QString dir = QFileDialog::getExistingDirectory(this, "选择测试图片文件夹", customDataset_);
            if (dir.isEmpty()) datasetMode_->setCurrentIndex(0);
            else {
                customDataset_ = dir;
                datasetMode_->setToolTip(dir);
            }
        } else {
            datasetMode_->setToolTip({});
        }
    });
    connect(noise_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this](double) { updatePreview(); });
    connect(contrast_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this](double) { updatePreview(); });
    connect(brightness_, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this](double) { updatePreview(); });
    connect(blur_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) { updatePreview(); });

    updateControls();
    updatePreview();
}

SimulatePage::~SimulatePage()
{
    if (runner_) {
        runner_->cancel();
        runner_->wait();
    }
}

void SimulatePage::showError(const QString& text)
{
    error_->setText(text);
    error_->setVisible(!text.isEmpty());
}

void SimulatePage::updateControls()
{
    const bool idle = !runner_;
    datasetMode_->setEnabled(idle);
    modelBtn_->setEnabled(idle);
    format_->setEnabled(idle);
    classes_->setEnabled(idle);
    fps_->setEnabled(idle);
    capacity_->setEnabled(idle);
    repeats_->setEnabled(idle);
    noise_->setEnabled(idle);
    contrast_->setEnabled(idle);
    brightness_->setEnabled(idle);
    blur_->setEnabled(idle);
    modelBtn_->setText(modelPath_.isEmpty() ? "选择模型" :
        modelBtn_->fontMetrics().elidedText(QFileInfo(modelPath_).fileName(), Qt::ElideMiddle, 190));
    modelBtn_->setToolTip(modelPath_);
    startBtn_->setEnabled(idle && !modelPath_.isEmpty());
    cancelBtn_->setEnabled(!idle);
    exportBtn_->setEnabled(idle && !reportDir_.isEmpty() &&
                           QFileInfo::exists(QDir(reportDir_).filePath("summary.csv")));
}

void SimulatePage::updatePreview()
{
    const Disturbance d{noise_->value(), contrast_->value(), brightness_->value(), blur_->currentData().toInt()};
    cv::Mat base;
    if (datasetMode_->currentIndex()==2) {
        QFile file(ui::steelPath("data/neu/images/scratches_300.jpg"));
        if (!file.open(QIODevice::ReadOnly)) return;
        auto bytes=file.readAll();
        base=cv::imdecode(cv::Mat(1,bytes.size(),CV_8U,bytes.data()),cv::IMREAD_COLOR);
        if (base.empty()) return;
    } else base=samplePart(true);
    const cv::Mat dist = applyDisturbance(base, d, 42);
    preview_->setImages(matToImage(base), matToImage(dist));
}

QString SimulatePage::ensureBuiltinDataset()
{
    if (!builtinDataset_ || !builtinDataset_->isValid()) {
        builtinDataset_ = std::make_unique<QTemporaryDir>();
        if (!builtinDataset_->isValid()) throw std::runtime_error("无法创建内置压测样图目录");
        const QDir dir(builtinDataset_->path());
        writePng(dir.filePath("01_scratch.png"), samplePart(true));
        writePng(dir.filePath("02_clean.png"), samplePart(false));
        writePng(dir.filePath("03_scratch.png"), samplePart(true));
        writePng(dir.filePath("04_clean.png"), samplePart(false));
    }
    return builtinDataset_->path();
}

void SimulatePage::startBenchmark()
{
    showError({});
    try {
        BenchmarkPlan plan;
        plan.dataset = datasetMode_->currentIndex()==2 ? ui::steelPath("data/neu/images") :
            datasetMode_->currentIndex() == 1 && !customDataset_.isEmpty()
            ? customDataset_ : ensureBuiltinDataset();
        if (!outputRoot_ || !outputRoot_->isValid()) {
            outputRoot_ = std::make_unique<QTemporaryDir>();
            if (!outputRoot_->isValid()) throw std::runtime_error("无法创建压测输出目录");
        }
        plan.output = outputRoot_->path();
        plan.capacity = capacity_->value();
        plan.repeats = repeats_->value();
        plan.warmup = 2;
        plan.seed = 42;

        DetectorConfig det;
        const auto labels = classes_->text().replace("，", ",").split(',', QString::SkipEmptyParts);
        for (const auto& l : labels) det.classNames.push_back(l.trimmed().toStdString());
        if (det.classNames.empty()) throw std::invalid_argument("请至少输入一个类别名称");
        det.format = YoloFormat(format_->currentIndex());
        det.intraOpNumThreads = 2;
        if (datasetMode_->currentIndex()==2) {
            det.intraOpNumThreads=4;
            det.confidenceThreshold=0.25f;
        }

        BenchmarkRun baseline;
        baseline.name = "基线工况";
        baseline.model = modelPath_;
        baseline.detector = det;
        baseline.fps = fps_->value();
        plan.runs.push_back(baseline);

        const Disturbance dist{noise_->value(), contrast_->value(), brightness_->value(), blur_->currentData().toInt()};
        const bool hasDisturbance = dist.noiseSigma > 0.0 || dist.contrast != 1.0 ||
                                    dist.brightness != 0.0 || dist.blurLength > 1;
        if (hasDisturbance) {
            BenchmarkRun stressed = baseline;
            stressed.name = "扰动工况";
            stressed.disturbance = dist;
            plan.runs.push_back(stressed);
        }

        reportDir_.clear();
        tableModel_->removeRows(0, tableModel_->rowCount());
        status_->setText("压测中…");
        runner_ = new VirtualLineSimulator(std::move(plan), this);
        connect(runner_, &QThread::finished, this, [this] {
            runner_->wait();
            const QString err = runner_->errorString();
            const auto results = runner_->results();
            const QString dir = runner_->reportDirectory();
            runner_->deleteLater();
            runner_ = nullptr;

            if (!err.isEmpty()) {
                status_->setText("压测异常");
                showError(err);
            } else if (results.empty()) {
                status_->setText("已取消");
            } else {
                reportDir_ = dir;
                status_->setText("压测完成");
                for (const auto& r : results) {
                    QList<QStandardItem*> row;
                    row << new QStandardItem(r.name)
                        << new QStandardItem(QString::number(r.processed))
                        << new QStandardItem(QString::number(r.dropped))
                        << new QStandardItem(QString::number(r.dropRate * 100.0, 'f', 1) + "%")
                        << new QStandardItem(QString::number(r.fps, 'f', 1))
                        << new QStandardItem(QString::number(r.meanMs, 'f', 2))
                        << new QStandardItem(QString::number(r.p95Ms, 'f', 2))
                        << new QStandardItem(QString::number(r.boxes))
                        << new QStandardItem(r.boxDelta > 0 ? "+" + QString::number(r.boxDelta)
                                                            : QString::number(r.boxDelta));
                    for (auto* cell : row) cell->setTextAlignment(Qt::AlignCenter);
                    tableModel_->appendRow(row);
                }
                const auto& primary = results.back();
                kpiFps_->setText(QString::number(primary.fps, 'f', 1));
                kpiMean_->setText(QString::number(primary.meanMs, 'f', 2));
                kpiP95_->setText(QString::number(primary.p95Ms, 'f', 2));
                kpiDrop_->setText(QString::number(primary.dropRate * 100.0, 'f', 1) + "%");
            }
            updateControls();
        });
        updateControls();
        runner_->start();
    } catch (const std::exception& e) {
        showError(QString::fromUtf8(e.what()));
        updateControls();
    }
}

bool SimulatePage::exportSummaryCsv(const QString& targetPath, QString* errorOut) const
{
    if (reportDir_.isEmpty()) {
        if (errorOut) *errorOut = "尚未生成可导出的压测报告";
        return false;
    }
    const QString srcPath = QDir(reportDir_).filePath("summary.csv");
    QFile src(srcPath);
    if (!src.open(QIODevice::ReadOnly)) {
        if (errorOut) *errorOut = "无法读取压测报告文件";
        return false;
    }
    QSaveFile dst(targetPath);
    const QByteArray payload = src.readAll();
    if (!dst.open(QIODevice::WriteOnly) || dst.write(payload) != payload.size() || !dst.commit()) {
        if (errorOut) *errorOut = "写入 CSV 文件失败";
        return false;
    }
    return true;
}

void SimulatePage::exportCsv()
{
    const QString dst = QFileDialog::getSaveFileName(this, "导出压测汇总 CSV",
        "virtual_line_summary.csv", "CSV 文件 (*.csv)");
    if (dst.isEmpty()) return;
    QString err;
    if (!exportSummaryCsv(dst, &err)) {
        showError(err);
    } else {
        showError({});
        status_->setText("已导出 CSV");
    }
}
