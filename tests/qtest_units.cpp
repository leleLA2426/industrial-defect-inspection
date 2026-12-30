#include <QtTest/QtTest>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QUuid>
#include "core/DefectDetector.h"
#include "core/ModuleServices.h"
#include "core/UserService.h"
#include "dao/DBManager.h"
#include "dao/DefectDao.h"

namespace {
// 构造符合 schema 规范的 JSON 框数组字符串（供 DAO 单元测试直接验证写入与查询）。
QString encodeBoxes(const std::vector<DetectionResult>& items)
{
    QJsonArray arr;
    for (const auto& d : items) {
        arr.append(QJsonObject{
            {"label", QString::fromStdString(d.className)},
            {"score", double(d.confidence)},
            {"x", d.box.x},
            {"y", d.box.y},
            {"w", d.box.width},
            {"h", d.box.height}
        });
    }
    return QString::fromUtf8(QJsonDocument(arr).toJson(QJsonDocument::Compact));
}
} // namespace

// 基于 Qt Test 的核心单元测试套件：覆盖登录认证、NMS 边界算法与缺陷记录 DAO。
class UnitTestSuite final : public QObject {
    Q_OBJECT

private slots:
    void initTestCase()
    {
        QVERIFY2(tempDir_.isValid(), "无法创建临时测试目录");
        DBConfig cfg;
        cfg.driver = "QSQLITE";
        cfg.database = tempDir_.filePath("qtest_units.sqlite");
        DBManager::instance().configure(cfg);

        adminPassword_ = QUuid::createUuid().toString();
        inspectorPassword_ = QUuid::createUuid().toString();

        UserService users;
        adminId_ = users.bootstrapAdmin("admin_ut", "测试管理员", adminPassword_);
        QVERIFY(adminId_ > 0);
        auto adminOpt = users.login("admin_ut", adminPassword_);
        QVERIFY(adminOpt.has_value());
        adminSession_.emplace(*adminOpt);

        inspectorId_ = users.create(*adminSession_,
            {"insp_ut", "一号质检员", Role::Inspector, true}, inspectorPassword_);
        QVERIFY(inspectorId_ > 0);

        disabledId_ = users.create(*adminSession_,
            {"disabled_ut", "停用质检员", Role::Inspector, false}, inspectorPassword_);
        QVERIFY(disabledId_ > 0);

        const auto lines = TaskService().lines(*adminSession_);
        QVERIFY(!lines.isEmpty());
        line1Id_ = lines.first().id;
        const auto tasks = TaskService().tasks(*adminSession_, line1Id_);
        QVERIFY(!tasks.isEmpty());
        task1Id_ = tasks.first().id;
    }

    void cleanupTestCase()
    {
        DBManager::instance().closeCurrentThread();
    }

    // ==================== 1. 登录认证逻辑单元测试 ====================

    // TC-UT-01: 正常登录认证
    void authNormalLogin()
    {
        UserService users;
        const auto session = users.login("insp_ut", inspectorPassword_);
        QVERIFY2(session.has_value(), "有效账号与正确密码应登录成功");
        QCOMPARE(session->id(), inspectorId_);
        const UserInfo info = users.profile(*session);
        QCOMPARE(info.username, QStringLiteral("insp_ut"));
        QCOMPARE(info.displayName, QStringLiteral("一号质检员"));
        QCOMPARE(info.role, Role::Inspector);
        QVERIFY(users.can(*session, Permission::Record));
        QVERIFY(!users.can(*session, Permission::ManageUsers));
    }

    // TC-UT-02: 密码错误拦截与失败审计
    void authWrongPassword()
    {
        UserService users;
        const auto before = LogService().page(*adminSession_,
            QDateTime::currentDateTimeUtc().addDays(-1),
            QDateTime::currentDateTimeUtc().addDays(1), 1, 200);
        const auto session = users.login("insp_ut", inspectorPassword_ + "_wrong");
        QVERIFY2(!session.has_value(), "错误密码不得签发会话");

        const auto after = LogService().page(*adminSession_,
            QDateTime::currentDateTimeUtc().addDays(-1),
            QDateTime::currentDateTimeUtc().addDays(1), 1, 200);
        QVERIFY(after.size() == before.size() + 1);
        QCOMPARE(after.first().action, QStringLiteral("LOGIN"));
        QCOMPARE(after.first().result, QStringLiteral("FAILURE"));
    }

    // TC-UT-03: 空输入与空白输入拦截
    void authEmptyInput()
    {
        UserService users;
        QVERIFY2(!users.login("", "").has_value(), "空账号与空密码应被拦截");
        QVERIFY2(!users.login("   ", inspectorPassword_).has_value(), "纯空白账号应被拦截");
        QVERIFY2(!users.login("insp_ut", "").has_value(), "空密码应被拦截");

        bool rejectedEmptyUser = false;
        try {
            users.create(*adminSession_, {"   ", "空白账号", Role::Inspector, true}, inspectorPassword_);
        } catch (const std::invalid_argument&) {
            rejectedEmptyUser = true;
        }
        QVERIFY2(rejectedEmptyUser, "创建空白用户名应抛出 invalid_argument");
    }

    // TC-UT-04: 已逻辑删除账号拦截与旧会话即时失效
    void authDeletedAccountBlocked()
    {
        UserService users;
        const QString tempPwd = QUuid::createUuid().toString();
        const Id tempUid = users.create(*adminSession_,
            {"to_delete", "待删除质检员", Role::Inspector, true}, tempPwd);
        const auto oldSession = users.login("to_delete", tempPwd);
        QVERIFY(oldSession.has_value());
        QVERIFY(users.can(*oldSession, Permission::Read));

        users.remove(*adminSession_, tempUid);
        QVERIFY2(!users.can(*oldSession, Permission::Read), "逻辑删除后已有会话必须立即失效");
        QVERIFY2(!users.login("to_delete", tempPwd).has_value(), "已逻辑删除账号不得再次登录");

        const auto activeUsers = users.list(*adminSession_, 1, 100);
        for (const auto& u : activeUsers) QVERIFY(u.id != tempUid);
    }

    // TC-UT-05: 禁用账号与 SQL 注入载荷拦截
    void authDisabledAndSqlInjectionBlocked()
    {
        UserService users;
        QVERIFY2(!users.login("disabled_ut", inspectorPassword_).has_value(), "停用账号不得登录");
        QVERIFY2(!users.login("admin_ut' OR '1'='1", "anything").has_value(), "SQL 注入载荷必须被参数化查询拦截");
        QVERIFY2(!users.login("admin_ut'--", "").has_value(), "注释型 SQL 注入载荷必须被拦截");
    }

    // ==================== 2. NMS 非极大值抑制算法边界测试 ====================

    // TC-UT-06: 无框输入边界测试
    void nmsEmptyInput()
    {
        const auto result = DefectDetector::applyNms({}, 0.45f);
        QVERIFY2(result.empty(), "空候选框输入应返回空数组");
    }

    // TC-UT-07: 同类完全重叠框去重测试（IoU = 1.0）
    void nmsIdenticalOverlapDedup()
    {
        std::vector<DetectionResult> boxes{
            {0, "scratch", 0.72f, cv::Rect(100, 120, 60, 40)},
            {0, "scratch", 0.95f, cv::Rect(100, 120, 60, 40)},
            {0, "scratch", 0.84f, cv::Rect(100, 120, 60, 40)}
        };
        const auto kept = DefectDetector::applyNms(boxes, 0.45f);
        QCOMPARE(int(kept.size()), 1);
        QCOMPARE(kept[0].classId, 0);
        QCOMPARE(QString::fromStdString(kept[0].className), QStringLiteral("scratch"));
        QVERIFY(std::abs(kept[0].confidence - 0.95f) < 1e-6f);
        QCOMPARE(kept[0].box.x, 100);
        QCOMPARE(kept[0].box.width, 60);
    }

    // TC-UT-08: 不同类别完全重叠框保留测试
    void nmsDifferentClassPreserved()
    {
        std::vector<DetectionResult> boxes{
            {0, "scratch", 0.88f, cv::Rect(200, 150, 80, 50)},
            {1, "dent",    0.92f, cv::Rect(200, 150, 80, 50)}
        };
        const auto kept = DefectDetector::applyNms(boxes, 0.45f);
        QCOMPARE(int(kept.size()), 2);
        // 输出按置信度降序：dent (0.92) 在前，scratch (0.88) 在后
        QCOMPARE(kept[0].classId, 1);
        QCOMPARE(kept[1].classId, 0);
        QVERIFY(kept[0].confidence > kept[1].confidence);
    }

    // TC-UT-09: IoU 阈值临界值（严格大于才抑制）与非法阈值拦截
    void nmsThresholdBoundaryAndInvalidInput()
    {
        // 两个 100x100 框向右平移 50px，交集 50x100=5000，并集 15000 -> IoU = 1/3 ≈ 0.3333
        // 两个 100x100 框向右平移 33px? 构造精确 IoU = 0.50: 框 A [0,0,60,10], 框 B [20,0,60,10]
        // 交集 40*10=400, 并集 600+600-400=800 -> IoU 精确等于 0.5
        std::vector<DetectionResult> boxes{
            {0, "scratch", 0.90f, cv::Rect(0, 0, 60, 10)},
            {0, "scratch", 0.75f, cv::Rect(20, 0, 60, 10)}
        };
        QCOMPARE(int(DefectDetector::applyNms(boxes, 0.50f).size()), 2); // IoU == threshold 不抑制
        QCOMPARE(int(DefectDetector::applyNms(boxes, 0.49f).size()), 1); // IoU > threshold 抑制

        bool rejectedNeg = false;
        try {
            DefectDetector::applyNms(boxes, -0.1f);
        } catch (const std::invalid_argument&) {
            rejectedNeg = true;
        }
        bool rejectedGt1 = false;
        try {
            DefectDetector::applyNms(boxes, 1.2f);
        } catch (const std::invalid_argument&) {
            rejectedGt1 = true;
        }
        QVERIFY2(rejectedNeg && rejectedGt1, "超出 [0,1] 的 NMS 阈值应抛出异常");
    }

    // ==================== 3. 缺陷记录 DAO 增删改查与 SQL 过滤测试 ====================

    // TC-UT-10: DAO 插入与分页查询（合格件 + 多缺陷不合格件）
    void daoInsertAndQuery()
    {
        auto db = DBManager::instance().connection();
        const QDateTime base = QDateTime::currentDateTimeUtc().addSecs(-60);

        DefectInput goodSample{task1Id_, 1, "ut/good_01.png", base, 8.5, {}};
        DefectInput badSample{
            task1Id_, 2, "ut/bad_02.png", base.addSecs(2), 11.2,
            {{1, "dent", 0.93f, cv::Rect(20, 30, 40, 40)},
             {0, "scratch", 0.81f, cv::Rect(80, 90, 50, 12)}}
        };
        {
            sql::Transaction tx(db);
            goodRecordId_ = DefectDao::insert(db, goodSample, encodeBoxes(goodSample.detections));
            badRecordId_ = DefectDao::insert(db, badSample, encodeBoxes(badSample.detections));
            tx.commit();
        }
        QVERIFY(goodRecordId_ > 0 && badRecordId_ > goodRecordId_);

        DefectFilter f;
        f.from = base.addSecs(-1);
        f.until = base.addSecs(10);
        const DefectPage p = DefectDao::page(db, f, 10, 0);
        QCOMPARE(p.total, qint64(2));
        QCOMPARE(p.rows.size(), 2);
        // 按 detected_at 倒序：badSample 在第 0 行
        QCOMPARE(p.rows[0].id, badRecordId_);
        QCOMPARE(p.rows[0].mainClass, QStringLiteral("dent"));
        QCOMPARE(p.rows[0].boxes.size(), 2);
        QCOMPARE(p.rows[0].reviewStatus, QStringLiteral("PENDING"));
        QCOMPARE(p.rows[1].id, goodRecordId_);
        QCOMPARE(p.rows[1].reviewStatus, QStringLiteral("NOT_REQUIRED"));
    }

    // TC-UT-11: DAO 复核状态更新与重复/冲突复核拦截
    void daoReviewUpdateAndDuplicateGuard()
    {
        auto db = DBManager::instance().connection();
        {
            sql::Transaction tx(db);
            DefectDao::review(db, badRecordId_, inspectorId_, Review::Confirm, "确认凹坑与划痕");
            tx.commit();
        }
        DefectFilter f;
        f.defectClass = "dent";
        const DefectPage after = DefectDao::page(db, f, 10, 0);
        QCOMPARE(after.total, qint64(1));
        QCOMPARE(after.rows.first().reviewStatus, QStringLiteral("CONFIRMED"));
        QCOMPARE(after.rows.first().reviewerId, inspectorId_);
        QCOMPARE(after.rows.first().reviewNote, QStringLiteral("确认凹坑与划痕"));

        // 重复复核同一记录必须被拒绝
        bool duplicateBlocked = false;
        try {
            sql::Transaction tx(db);
            DefectDao::review(db, badRecordId_, inspectorId_, Review::FalsePositive, "二次修改");
            tx.commit();
        } catch (const std::logic_error&) {
            duplicateBlocked = true;
        }
        QVERIFY2(duplicateBlocked, "已复核记录不得被重复修改");

        // 对合格件执行 Confirm（与原判冲突）必须被拒绝
        bool conflictBlocked = false;
        try {
            sql::Transaction tx(db);
            DefectDao::review(db, goodRecordId_, inspectorId_, Review::Confirm, "冲突状态");
            tx.commit();
        } catch (const std::logic_error&) {
            conflictBlocked = true;
        }
        QVERIFY2(conflictBlocked, "对原判合格件调用 Confirm 必须被拒绝");
    }

    // TC-UT-12: DAO 多条件 SQL 过滤（产线/时间/次要缺陷类别）与 SQL 注入防御
    void daoSqlFiltersAndInjectionGuard()
    {
        // 新增第二条产线及任务写入独立样本，验证 lineId 隔离过滤
        TaskService taskSvc;
        const Id line2 = taskSvc.addLine(*adminSession_, {0, adminId_, "UT-L02", "测试二号线", "B区", "RUNNING"});
        const Id task2 = taskSvc.addTask(*adminSession_, {0, line2, "UT-T02", "二号线检测", "models/x.onnx", "DRAFT", {}});
        taskSvc.changeStatus(*adminSession_, task2, "DRAFT", "RUNNING");

        auto db = DBManager::instance().connection();
        const QDateTime t2 = QDateTime::currentDateTimeUtc().addSecs(-20);
        DefectInput line2Sample{
            task2, 1, "ut/line2_crack.png", t2, 9.4,
            {{2, "crack", 0.89f, cv::Rect(10, 10, 25, 60)}}
        };
        Id line2RecordId = 0;
        {
            sql::Transaction tx(db);
            line2RecordId = DefectDao::insert(db, line2Sample, encodeBoxes(line2Sample.detections));
            tx.commit();
        }
        QVERIFY(line2RecordId > 0);

        // 按次要缺陷类别 scratch 过滤应命中 badRecordId_（主类别为 dent，次要框为 scratch）
        DefectFilter byMinorClass;
        byMinorClass.defectClass = "scratch";
        QCOMPARE(DefectDao::page(db, byMinorClass, 10, 0).total, qint64(1));

        // 按产线 line2 过滤仅命中 line2Sample
        DefectFilter byLine;
        byLine.lineId = line2;
        const DefectPage line2Page = DefectDao::page(db, byLine, 10, 0);
        QCOMPARE(line2Page.total, qint64(1));
        QCOMPARE(line2Page.rows.first().id, line2RecordId);

        // 左闭右开时间区间：[t2, t2) 边界上 until=t2 必须排除 t2 本身
        DefectFilter byTime;
        byTime.lineId = line2;
        byTime.from = t2.addSecs(-5);
        byTime.until = t2;
        QCOMPARE(DefectDao::page(db, byTime, 10, 0).total, qint64(0));

        // SQL 注入字符串作为类别过滤参数应返回 0 条且不破坏表结构
        DefectFilter injection;
        injection.defectClass = "scratch' OR '1'='1";
        QCOMPARE(DefectDao::page(db, injection, 10, 0).total, qint64(0));
    }

    // TC-UT-13: 唯一约束回滚与误报逻辑剔除/追溯测试
    void daoUniqueSampleAndLogicalExclusion()
    {
        auto db = DBManager::instance().connection();
        const QDateTime ts = QDateTime::currentDateTimeUtc().addSecs(-15);

        // 写入一条待复核记录并验证重复 sample_no 触发唯一约束失败
        DefectInput dup{
            task1Id_, 3, "ut/fp_03.png", ts, 10.0,
            {{0, "scratch", 0.77f, cv::Rect(5, 5, 30, 20)}}
        };
        Id fpId = 0;
        {
            sql::Transaction tx(db);
            fpId = DefectDao::insert(db, dup, encodeBoxes(dup.detections));
            tx.commit();
        }
        bool uniqueFailed = false;
        try {
            sql::Transaction tx(db);
            DefectDao::insert(db, dup, encodeBoxes(dup.detections));
            tx.commit();
        } catch (const std::exception&) {
            uniqueFailed = true;
        }
        QVERIFY2(uniqueFailed, "同一任务重复 sample_no 应触发唯一约束异常并回滚");

        // 标记误报实现“逻辑剔除”：默认查询不可见，开启 includeFalsePositives 可追溯原记录
        {
            sql::Transaction tx(db);
            DefectDao::review(db, fpId, inspectorId_, Review::FalsePositive, "反光误报剔除");
            tx.commit();
        }
        DefectFilter defaultFilter;
        defaultFilter.lineId = line1Id_;
        defaultFilter.defectClass = "scratch";
        QCOMPARE(DefectDao::page(db, defaultFilter, 10, 0).total, qint64(1)); // 仅保留已确认的 badRecordId_

        defaultFilter.includeFalsePositives = true;
        QCOMPARE(DefectDao::page(db, defaultFilter, 10, 0).total, qint64(2)); // 含被剔除的 fpId
    }

private:
    QTemporaryDir tempDir_;
    QString adminPassword_;
    QString inspectorPassword_;
    Id adminId_ = 0;
    Id inspectorId_ = 0;
    Id disabledId_ = 0;
    Id line1Id_ = 0;
    Id task1Id_ = 0;
    Id goodRecordId_ = 0;
    Id badRecordId_ = 0;
    std::optional<Session> adminSession_;
};

QTEST_GUILESS_MAIN(UnitTestSuite)
#include "qtest_units.moc"
