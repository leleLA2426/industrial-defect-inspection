#include <QtTest/QtTest>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QLabel>
#include <QPushButton>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QThreadPool>
#include <QUuid>
#include <QtCharts/QBarSeries>
#include <QtCharts/QChart>
#include <QtCharts/QChartView>
#include <QtCharts/QLineSeries>
#include <QtCharts/QPieSeries>
#include <opencv2/imgcodecs.hpp>
#include <atomic>
#include "core/DefectService.h"
#include "core/LiveInspection.h"
#include "core/ModuleServices.h"
#include "core/UserService.h"
#include "dao/DBManager.h"
#include "simulator/VirtualLineSimulator.h"
#include "ui/SamplePart.h"
#include "ui/StatsPage.h"
#include "ui/UiKit.h"

QT_CHARTS_USE_NAMESPACE

namespace {
bool writePngFile(const QString& path, const cv::Mat& bgr)
{
    std::vector<uchar> buf;
    if (!cv::imencode(".png", bgr, buf)) return false;
    QSaveFile f(path);
    return f.open(QIODevice::WriteOnly) &&
           f.write(reinterpret_cast<const char*>(buf.data()), qint64(buf.size())) == qint64(buf.size()) &&
           f.commit();
}

template<class F>
bool waitUntil(F predicate, int timeoutMs = 15000)
{
    QElapsedTimer timer;
    timer.start();
    while (!predicate() && timer.elapsed() < timeoutMs) {
        QCoreApplication::processEvents();
        QThread::msleep(10);
    }
    return predicate();
}
} // namespace

// 基于 Qt Test 的端到端集成测试套件：
// 覆盖 模拟产线推图 -> ONNX 推理 -> 检出缺陷触发告警 -> 写入 MySQL/SQLite -> 统计看板更新 全闭环。
class IntegrationTestSuite final : public QObject {
    Q_OBJECT

private slots:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QVERIFY2(tempDir_.isValid(), "无法创建集成测试临时目录");

        modelPath_ = QDir(QCoreApplication::applicationDirPath()).filePath("models/inspection_sample.onnx");
        QVERIFY2(QFileInfo::exists(modelPath_), "缺少演示 ONNX 模型 tests/fixtures/inspection_sample.onnx");

        // CI 环境设置 INSPECTION_TEST_FIXTURES=1 时连接真实 MySQL 8.0；本地默认使用独立 SQLite 文件。
        DBConfig cfg;
        if (qEnvironmentVariable("INSPECTION_TEST_FIXTURES") == "1") {
            cfg = DBConfig::fromEnvironment();
        } else {
            cfg.driver = "QSQLITE";
            cfg.database = tempDir_.filePath("qtest_integration.sqlite");
        }
        driverName_ = cfg.driver;
        qInfo() << "IntegrationTestSuite database driver:" << driverName_;
        DBManager::instance().configure(cfg);

        const QString password = QUuid::createUuid().toString();
        UserService users;
        const Id adminId = users.bootstrapAdmin("e2e_admin", "集成测试管理员", password);
        QVERIFY(adminId > 0);
        auto sessionOpt = users.login("e2e_admin", password);
        QVERIFY(sessionOpt.has_value());
        session_.emplace(*sessionOpt);
        profile_ = users.profile(*session_);

        TaskService taskSvc;
        lineId_ = taskSvc.addLine(*session_, {0, adminId, "E2E-L01", "端到端验证产线", "测试车间", "RUNNING"});
        QVERIFY(lineId_ > 0);
        // 设定良率窗口 5 件（下限 90%）、连续缺陷上限 3 件，确保连续不良样本稳定触发两类告警。
        Thresholds rules{0.50, 0.45, 0.90, 5, 3};
        taskId_ = taskSvc.addTask(*session_,
            {0, lineId_, "E2E-T01", "轴承表面缺陷端到端任务", "models/inspection_sample.onnx", "DRAFT", rules});
        QVERIFY(taskId_ > 0);
        taskSvc.changeStatus(*session_, taskId_, "DRAFT", "RUNNING");
    }

    void cleanupTestCase()
    {
        QThreadPool::globalInstance()->waitForDone();
        DBManager::instance().closeCurrentThread();
    }

    // TC-IT-01: 模拟产线推图 + 工况扰动 + ONNX 推理与 CSV 汇总闭环
    void pipelineSimulatorToOnnxInference()
    {
        const QString datasetDir = tempDir_.filePath("dataset");
        const QString outputDir = tempDir_.filePath("reports");
        QVERIFY(QDir().mkpath(datasetDir));
        // 3 张划痕件 + 1 张合格件，每轮共 4 帧，重复 2 轮共 8 帧（预期检出 6 个划痕框）。
        QVERIFY(writePngFile(datasetDir + "/01_scratch.png", samplePart(true)));
        QVERIFY(writePngFile(datasetDir + "/02_scratch.png", samplePart(true)));
        QVERIFY(writePngFile(datasetDir + "/03_scratch.png", samplePart(true)));
        QVERIFY(writePngFile(datasetDir + "/04_clean.png", samplePart(false)));

        BenchmarkPlan plan;
        plan.dataset = datasetDir;
        plan.output = outputDir;
        plan.capacity = 4;
        plan.repeats = 2;
        plan.warmup = 1;
        plan.seed = 2026;

        DetectorConfig det;
        det.classNames = {"scratch"};
        det.confidenceThreshold = 0.50f;
        det.nmsThreshold = 0.45f;
        det.intraOpNumThreads = 2;
        det.format = YoloFormat::V8;

        BenchmarkRun baseline;
        baseline.name = "baseline";
        baseline.model = modelPath_;
        baseline.detector = det;
        baseline.fps = 0;
        plan.runs.push_back(baseline);

        BenchmarkRun disturbed = baseline;
        disturbed.name = "disturbed";
        disturbed.disturbance = {4.0, 1.02, -3.0, 3};
        plan.runs.push_back(disturbed);

        VirtualLineSimulator simulator(std::move(plan));
        simulator.start();
        QVERIFY2(simulator.wait(20000), "模拟产线执行超时");
        QVERIFY2(simulator.errorString().isEmpty(), qPrintable(simulator.errorString()));
        QCOMPARE(int(simulator.results().size()), 2);

        const auto& baseRun = simulator.results()[0];
        QCOMPARE(baseRun.processed, qint64(8));
        QCOMPARE(baseRun.dropped, qint64(0));
        QCOMPARE(baseRun.positiveFrames, qint64(6));
        QCOMPARE(baseRun.boxes, qint64(6));
        QVERIFY(QFileInfo::exists(QDir(simulator.reportDirectory()).filePath("summary.csv")));
        QVERIFY(QFileInfo::exists(QDir(simulator.reportDirectory()).filePath("frames.csv")));
    }

    // TC-IT-02: 后台 QThread 推图 -> ONNX 推理 -> 检出缺陷触发告警 -> 写入 MySQL/SQLite
    void pipelineLiveInferenceAlertAndDatabase()
    {
        LiveConfig cfg;
        cfg.source = LiveConfig::Sample;
        cfg.model = modelPath_;
        cfg.sample = samplePart;
        cfg.detector.classNames = {"scratch"};
        cfg.detector.confidenceThreshold = 0.50f;
        cfg.detector.nmsThreshold = 0.45f;
        cfg.detector.intraOpNumThreads = 2;
        cfg.detector.format = YoloFormat::V8;
        cfg.writer = session_;
        cfg.task = taskId_;

        std::atomic<int> seenFrames{0};
        LiveInspection* worker = nullptr;
        // 前 12 帧带划痕、第 13–15 帧为合格件；满 15 帧立刻请求停止，保证确定性入库 15 条。
        worker = new LiveInspection(std::move(cfg), [&](LiveFrame frame) {
            seenFrames.store(frame.count);
            if (frame.count >= 15) worker->requestInterruption();
            worker->acknowledge();
        }, nullptr);
        worker->setThreshold(50);
        worker->start();
        QVERIFY2(worker->wait(20000), "实时推理入库线程超时");
        const QString err = worker->errorAfterWait();
        delete worker;
        QVERIFY2(err.isEmpty(), qPrintable(err));
        QCOMPARE(seenFrames.load(), 15);

        // 校验数据库写入的 15 条检测记录（12 条划痕不良 + 3 条合格件）
        DefectService defects;
        DefectFilter filter;
        filter.lineId = lineId_;
        const DefectPage page = defects.page(*session_, filter, 1, 50);
        QCOMPARE(page.total, qint64(15));
        int defectiveCount = 0;
        for (const auto& r : page.rows) {
            if (!r.boxes.isEmpty()) {
                ++defectiveCount;
                if (firstDefectRecordId_ == 0) firstDefectRecordId_ = r.id;
                QCOMPARE(r.mainClass, QStringLiteral("scratch"));
                QCOMPARE(r.reviewStatus, QStringLiteral("PENDING"));
            }
        }
        QCOMPARE(defectiveCount, 12);
        QVERIFY(firstDefectRecordId_ > 0);

        // 校验检出缺陷自动触发的两类告警：连续 3 件缺陷告警 + 5 件窗口低良率告警
        AlertService alertSvc;
        const auto alerts = alertSvc.list(*session_, {}, 100);
        int consecutiveAlerts = 0;
        int lowYieldAlerts = 0;
        for (const auto& a : alerts) {
            if (a.taskId != taskId_) continue;
            if (a.type == "CONSECUTIVE_DEFECT") ++consecutiveAlerts;
            if (a.type == "LOW_YIELD") ++lowYieldAlerts;
        }
        QCOMPARE(consecutiveAlerts, 1); // 样本 3 触发一次连续 3 件缺陷告警
        QCOMPARE(lowYieldAlerts, 11);   // 样本 5..15 每个满 5 件窗口良率均 < 90%
    }

    // TC-IT-03: 统计看板（StatsService + Qt Charts StatsPage）数据同步更新与复核联动
    void pipelineDashboardUpdateAndReviewFeedback()
    {
        const QDate todayUtc = QDateTime::currentDateTimeUtc().date();
        const QDateTime fromUtc(todayUtc.addDays(-6), QTime(0, 0, 0), Qt::UTC);
        const QDateTime untilUtc(todayUtc.addDays(1), QTime(0, 0, 0), Qt::UTC);

        // 1. 先验证 StatsService 聚合结果
        const Dashboard raw = StatsService().summary(*session_, fromUtc, untilUtc, lineId_);
        QCOMPARE(raw.total, qint64(15));
        QCOMPARE(raw.good, qint64(3));
        QCOMPARE(raw.categories.size(), 1);
        QCOMPARE(raw.categories.first().label, QStringLiteral("scratch"));
        QCOMPARE(raw.categories.first().boxes, qint64(12));
        QCOMPARE(raw.days.size(), 1);

        // 2. 实例化真实 Qt Charts 看板页面并验证异步刷新的 KPI 与双图表
        ui::Identity id{session_, profile_, driverName_ == "QMYSQL" ? "MySQL" : "SQLite"};
        StatsPage dashboard(id);
        dashboard.resize(1120, 760);
        dashboard.show();

        auto* totalLbl = dashboard.findChild<QLabel*>("statsTotal");
        auto* goodLbl = dashboard.findChild<QLabel*>("statsGood");
        auto* badLbl = dashboard.findChild<QLabel*>("statsBad");
        auto* yieldLbl = dashboard.findChild<QLabel*>("statsYield");
        auto* catView = dashboard.findChild<QChartView*>("categoryChart");
        auto* trendView = dashboard.findChild<QChartView*>("trendChart");
        QVERIFY(totalLbl && goodLbl && badLbl && yieldLbl && catView && trendView);

        QVERIFY2(waitUntil([&] { return totalLbl->text() == "15"; }), "统计看板未加载出 15 条检测数据");
        QCOMPARE(goodLbl->text(), QStringLiteral("3"));
        QCOMPARE(badLbl->text(), QStringLiteral("12"));
        QCOMPARE(yieldLbl->text(), QStringLiteral("20.0%"));
        QVERIFY(!catView->chart()->series().isEmpty());
        QVERIFY(catView->chart()->series().first()->type() == QAbstractSeries::SeriesTypePie);
        QVERIFY(trendView->chart()->series().size() >= 2); // 目标线 + 日良率折线

        // 3. 人工复核剔除 1 条误报后刷新看板，验证良品数 +1、不良数 -1、良率升至 26.7%
        DefectService().review(*session_, firstDefectRecordId_, Review::FalsePositive, "端到端集成复核误报");
        dashboard.refresh();
        QVERIFY2(waitUntil([&] { return goodLbl->text() == "4" && badLbl->text() == "11"; }),
                 "人工复核后统计看板未联动更新");
        QCOMPARE(yieldLbl->text(), QStringLiteral("26.7%"));

        // 切换柱状图模式验证 Qt Charts 柱状图正常渲染
        auto* barBtn = dashboard.findChild<QPushButton*>("barMode");
        QVERIFY(barBtn != nullptr);
        barBtn->click();
        QVERIFY(catView->chart()->series().first()->type() == QAbstractSeries::SeriesTypeBar);
        dashboard.close();
    }

private:
    QTemporaryDir tempDir_;
    QString modelPath_;
    QString driverName_;
    std::optional<Session> session_;
    UserInfo profile_;
    Id lineId_ = 0;
    Id taskId_ = 0;
    Id firstDefectRecordId_ = 0;
};

QTEST_MAIN(IntegrationTestSuite)
#include "qtest_integration.moc"
