#include "DefectService.h"
#include "UserService.h"
#include "dao/AlertDao.h"
#include "dao/DBManager.h"
#include "dao/DefectDao.h"
#include "dao/LogDao.h"
#include <QJsonDocument>
#include <QThread>
#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <stdexcept>

namespace {
// 入库前检查坐标和置信度，按分数降序序列化。由 MySQL 从首框派生主类别与置信度。
QString serialize(DefectInput& input)
{
    if (input.taskId == 0 || input.sampleNo == 0 || !input.detectedAt.isValid() ||
        input.imagePath.trimmed().isEmpty() || input.imagePath.size() > 512 ||
        !std::isfinite(input.inferenceMs) || input.inferenceMs < 0 || input.inferenceMs >= 1e9)
        throw std::invalid_argument("检测输入参数无效");
    for (const auto& item : input.detections) {
        const auto label = QString::fromStdString(item.className);
        const auto& b = item.box;
        if (label.trimmed().isEmpty() || label.size() > 80 ||
            !(item.confidence >= 0 && item.confidence <= 1) ||
            b.x < 0 || b.y < 0 || b.width <= 0 || b.height <= 0)
            throw std::invalid_argument("缺陷框、类别或概率无效");
    }
    std::stable_sort(input.detections.begin(), input.detections.end(),
                     [](const auto& a, const auto& b) { return a.confidence > b.confidence; });
    QJsonArray boxes;
    for (const auto& item : input.detections) {
        const auto& b = item.box;
        boxes.append(QJsonObject{{"label", QString::fromStdString(item.className)},
            {"score", double(item.confidence)}, {"x", b.x}, {"y", b.y}, {"w", b.width}, {"h", b.height}});
    }
    return QString::fromUtf8(QJsonDocument(boxes).toJson(QJsonDocument::Compact));
}

Id persist(const Session& actor, DefectInput& input)
{
    const auto boxes = serialize(input);
    auto db = DBManager::instance().connection();
    sql::Transaction tx(db);
    UserService::require(db, actor, Permission::Record);
    const auto rules = AlertDao::lockRules(db, input.taskId, input.sampleNo);
    const auto id = DefectDao::insert(db, input, boxes);
    AlertDao::evaluate(db, input.taskId, input.sampleNo, rules);
    tx.commit();
    return id;
}
} // namespace

// 只有工作线程接触其 QMYSQL 句柄。互斥锁仅保护队列，耗时 SQL 在锁外执行。
class DefectService::Writer final : public QThread {
    using Job = std::packaged_task<Id()>;
public:
    explicit Writer(size_t capacity) : capacity_(capacity)
    {
        if (capacity == 0) throw std::invalid_argument("写入队列容量应为正数");
        start();
    }

    ~Writer() override
    {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            closing_ = true;
        }
        ready_.notify_one();
        wait();
    }

    std::future<Id> submit(Job job)
    {
        auto result = job.get_future();
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (closing_ || jobs_.size() >= capacity_)
                throw std::runtime_error("检测写入队列已关闭或已满");
            jobs_.push_back(std::move(job));
        }
        ready_.notify_one();
        return result;
    }

private:
    void run() override
    {
        for (;;) {
            std::unique_lock<std::mutex> lock(mutex_);
            ready_.wait(lock, [&]{ return closing_ || !jobs_.empty(); });
            if (jobs_.empty()) break;
            auto job = std::move(jobs_.front());
            jobs_.pop_front();
            lock.unlock();
            job(); // packaged_task 自动捕获异常，单条失败不终止工作线程
        }
        DBManager::instance().closeCurrentThread();
    }
    const size_t capacity_;
    std::mutex mutex_;
    std::condition_variable ready_;
    std::deque<Job> jobs_;
    bool closing_ = false;
};

DefectService::DefectService(size_t capacity) : writer_(std::make_unique<Writer>(capacity)) {}
DefectService::~DefectService() = default;

std::future<Id> DefectService::saveAsync(Session actor, DefectInput input)
{
    return writer_->submit(std::packaged_task<Id()>(
        [actor = std::move(actor), input = std::move(input)]() mutable { return persist(actor, input); }));
}

DefectPage DefectService::page(const Session& actor, const DefectFilter& filter, int page, int pageSize)
{
    if (page < 1 || pageSize < 1 || pageSize > 200 ||
        (filter.from.isValid() && filter.until.isValid() && filter.from >= filter.until))
        throw std::invalid_argument("时间区间或分页参数无效");
    auto db = DBManager::instance().connection();
    sql::Transaction tx(db);
    UserService::require(db, actor, Permission::Read);
    auto result = DefectDao::page(db, filter, pageSize, qint64(page - 1) * pageSize);
    tx.commit();
    return result;
}

void DefectService::review(const Session& actor, Id id, Review decision, const QString& note)
{
    if (note.size() > 500) throw std::invalid_argument("复核说明超过 500 字符");
    auto db = DBManager::instance().connection();
    sql::Transaction tx(db);
    UserService::require(db, actor, Permission::Review);
    DefectDao::review(db, id, actor.id(), decision, note);
    const auto action = decision == Review::Confirm ? "CONFIRMED" :
                        decision == Review::Missed ? "MISSED" : "FALSE_POSITIVE";
    LogDao::append(db, actor.id(), "REVIEW", "defect_record", id, true, {{"review_status", action}});
    tx.commit();
}
