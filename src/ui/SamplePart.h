#pragma once
#include <opencv2/core.hpp>

// 返回共享、只读的合成轴承图。静态缓存由 C++ 管理，调用方需要修改时先 clone。
cv::Mat samplePart(bool scratched);
