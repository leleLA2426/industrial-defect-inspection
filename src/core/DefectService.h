#pragma once
#include "model/BusinessTypes.h"
#include <future>
#include <memory>

// 一个实例维护一条 FIFO 写入队列。析构时停止接收、排空队列并回收工作线程。
class DefectService final {
public:
    explicit DefectService(size_t capacity = 256);
    ~DefectService();
    DefectService(const DefectService&) = delete;
    DefectService& operator=(const DefectService&) = delete;

    // 将会话和检测值复制/移动进队列。队满立即抛异常，写入错误通过 future 传递。
    std::future<Id> saveAsync(Session actor, DefectInput input);
    DefectPage page(const Session& actor, const DefectFilter& filter = {},
                    int page = 1, int pageSize = 50);
    void review(const Session& actor, Id id, Review decision, const QString& note = {});
private:
    class Writer;
    std::unique_ptr<Writer> writer_;
};
