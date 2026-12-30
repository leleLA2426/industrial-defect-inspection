#pragma once

#include <opencv2/core.hpp>
#include <chrono>
#include <deque>
#include <utility>

namespace line_detail {
struct Frame {
    size_t index;
    cv::Mat pixels;
    std::chrono::steady_clock::time_point arrival;
};

// 相机与推理线程在同一把外部互斥锁下调用，便于条件变量原子地检查队列状态。
// tryPush 拒绝新帧时保持原有顺序，临时帧离开作用域后由 cv::Mat 释放像素。
class FrameQueue {
public:
    explicit FrameQueue(size_t capacity) : capacity_(capacity) {}
    bool empty() const { return frames_.empty(); }
    bool full() const { return size() >= capacity_; }
    size_t size() const { return frames_.size(); }

    bool tryPush(Frame frame)
    {
        if (full()) return false;
        frames_.push_back(std::move(frame));
        return true;
    }

    // 前置条件为队列非空，调用方在等待条件满足后取走队首图像。
    Frame pop()
    {
        auto frame = std::move(frames_.front());
        frames_.pop_front();
        return frame;
    }

private:
    const size_t capacity_;
    std::deque<Frame> frames_;
};
} // namespace line_detail
