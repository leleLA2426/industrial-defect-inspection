# 第三步 · 虚拟产线与边缘设备压测

[模拟器接口](../src/simulator/VirtualLineSimulator.h) · [双线程流水线](../src/simulator/VirtualLineSimulator.cpp) · [配置解析](../src/simulator/BenchmarkPlan.cpp) · [统计与 CSV](../src/simulator/BenchmarkReport.cpp) · [命令行入口](../src/simulator/main_benchmark.cpp) · [回归测试](../tests/test_simulator.cpp)

## 快速运行

命令行程序只依赖 Qt 5.12.11 Core、OpenCV 4 和 ONNX Runtime。Windows 下使用配套的 MSVC x64 库。以下示例从项目根目录执行，按实际安装位置修改三个路径。

```powershell
$qt = "D:/Qt/5.12.11/msvc2017_64"
$cv = "D:/opencv/build/x64/vc16"
$ort = "D:/sdk/onnxruntime-win-x64-1.23.2"
$env:Path = "$qt/bin;$cv/bin;$ort/lib;$env:Path"
cmake -S . -B build-line -G "Visual Studio 17 2022" -A x64 `
  -DBUILD_GUI=OFF -DBUILD_SIMULATOR=ON "-DQT_ROOT=$qt" `
  "-DOpenCV_DIR=$cv/lib" "-DONNXRUNTIME_ROOT=$ort"
cmake --build build-line --config Release --parallel 4
ctest --test-dir build-line -C Release --output-on-failure
./build-line/Release/line_benchmark.exe examples/line-demo.json
./build-line/Release/line_benchmark.exe examples/line-load.json
```

Linux 使用相同的 CMake 选项，省略 Visual Studio 生成器和 `-A x64`，增加 `-DCMAKE_BUILD_TYPE=Release`。构建后运行 `./build-line/line_benchmark examples/line-demo.json`。程序会打印每组结果和独立报告目录，默认位于 `out/benchmarks/benchmark-xxxxxx/`。

| 计划文件 | 用途 |
| --- | --- |
| [line-demo.json](../examples/line-demo.json) | 随仓库的纯色样图和微型模型。通过采样 RGB 像素生成部分候选分数，验证固定种子、检出框数变化和节拍。纯色图模糊前后相同，运动方向另有脉冲图回归测试 |
| [line-load.json](../examples/line-load.json) | 动态输入设为 2560 × 2560，主要通过预处理增加负荷。模型输出固定，框坐标可能全部落在补边。只用于验证排队和过载 |
| [line-industrial.json](../examples/line-industrial.json) | 工业对照实验模板。需自行填入真实图片、模型、类别顺序和阈值。缺少某个模型时移除对应工况 |

示例不能用于声称工业检测精度、真实模型帧率或量化加速比。

## 线程与内存

```mermaid
flowchart LR
    P["测试集按文件名排序"] --> A["相机 QThread 读图并注入扰动"]
    A --> S{"队列有空间"}
    S -->|有| Q["限长 FIFO"]
    S -->|实时模式已满| D["记录丢帧并释放图像"]
    S -->|全量模式已满| W["条件变量等待"]
    W --> S
    Q --> C["推理 QThread 独占 DefectDetector"]
    C --> R["汇总逐帧统计"]
    D --> R
    R --> F["frames.csv 和 summary.csv"]
```

- 每个工况依次执行，推理线程加载模型并预热，随后启动独立的相机线程。计时使用单调时钟。读图、扰动、推理、写文件均在队列锁外执行。
- 图像通过移动 `cv::Mat` 进入队列，容量仅包括排队中的图像。另有相机当前帧、推理当前帧、扰动临时缓冲和模型内存。单张 BGR 图像约占宽 × 高 × 3 字节。统计只保留逐帧标量，内存仍随本轮帧数线性增长，长时间试验可分批运行。
- 相机完成后消费者排空队列。异常和取消会唤醒等待中的线程，正在执行的 ONNX 推理返回后退出。整套计划成功才保留 CSV，损坏图片会中止并报错。每次运行使用新目录。
- Qt Widgets 中在主线程创建模拟器并调用 `start()`，连接继承的 `QThread::finished` 读取 `errorString()`、`results()`、`reportDirectory()`。停止时调用 `cancel()`，结束后再 `deleteLater()`。一个对象对应一次计划。GUI 不应调用阻塞式 `wait()`。

## 参数与扰动

路径相对 JSON 所在目录解析。仅扫描测试集目录第一层，支持 JPG、JPEG、PNG、BMP、TIF、TIFF、WebP。按文件名排序后重复 `repeats` 轮。同一序号在各个工况使用相同图片和同一随机种子，重复轮次会改变噪声样本。

| 参数 | 含义 |
| --- | --- |
| `dataset`、`output`、`classes` | 测试目录、报告根目录、按训练类别 ID 排列的类别名 |
| `capacity`、`repeats`、`warmup`、`seed` | 队列容量、整套图片重复次数、首图预热次数、噪声种子 |
| `confidence`、`nms` | 全组统一的置信度和 NMS 阈值 |
| `runs[].name`、`model`、`threads` | 唯一工况名、ONNX 路径、IntraOpNumThreads。0 使用运行库默认值 |
| `fps` | 0 或省略时不限速，队列满则等待。正数按设定节拍送图，队列满丢弃新帧 |
| `format`、`width`、`height` | 支持 v8、v8_rows、v5。宽高仅用于动态输入，固定输入以模型为准 |
| `blurLength` | 水平运动模糊长度，正奇数。1 关闭。可结合传送带速度和曝光时间设置像素长度 |
| `contrast`、`brightness` | 调光后像素为对比度倍数 × 原像素 + 亮度偏移。默认 1 和 0 |
| `noiseSigma` | 独立高斯噪声标准差，以 0 至 255 灰度为单位。0 关闭 |

每帧依次进行水平模糊、调光、加噪，最后饱和转换到 8 位。参数按工况配置，三类扰动可组合。当前命令行使用 CPU。量化模型须保留 FP32 输入和输出，如内部进行 Q/DQ 量化的兼容模型。直接要求 INT8 或 UINT8 输入输出的模型需要另写量化适配。

## CSV 与统计口径

**frames.csv** 每个工况的每个采集序号一行。按 `run`、`sequence` 定位样本，`image` 保存文件名，`status` 区分 processed 和 dropped。丢帧没有检测结果，后续耗时、框数和差值留空。

- `capture_ms` 为读图、解码和扰动时间。`arrival_ms` 为相对开始时刻的交付时间，第一帧实时交付安排在第一个周期结束。相机来不及供帧时不会无限追补过期节拍。
- `queue_depth` 为交付后队列长度，`queue_ms` 为入队至出队的等待时间。`preprocess_ms`、`inference_ms`、`postprocess_ms` 为引擎内部计时。
- `latency_ms` 从入队到检测返回，含排队，不含采图、节拍等待、模型加载、预热和 CSV 写入。压测工具不执行 UI 绘制或数据库写入。

**summary.csv** 每个工况一行，保留模型、动态尺寸配置、线程数、帧率和扰动参数。以下统计可以通过逐帧表复算。

| 字段 | 计算方式 |
| --- | --- |
| mean_ms、p95_ms | 仅使用处理成功的延迟。P95 为升序第 ceil(0.95 × 成功帧数) 个值 |
| offered_fps | 全部交付尝试数除以从开始到最后一次交付的秒数，包含队列拒绝的帧 |
| throughput_fps | 成功处理帧数除以实测总秒数，包含采集、供帧等待和队列排空 |
| drop_rate | dropped / offered，范围 0 至 1。只统计队列满引起的丢帧 |
| boxes、positive_frames | 通过 NMS 的缺陷框总数、至少一个缺陷框的帧数 |
| paired_frames、paired_box_delta | 与首组都成功处理的帧数，以及这些帧上本组框数减首组框数的总和 |

## 如何确定边缘硬件的处理极限

1. 固定设备电源模式、模型、相机分辨率、阈值和数据顺序。先用全量模式逐个改变线程数或模型，记录吞吐量、各阶段耗时和检测结果。重复运行并监视 CPU 温度、内存和热降频。
2. 固定较合适的线程配置，从 15、30、60 FPS 逐级增加。先检查实际供帧率是否接近设定值。如果明显偏低，应排查磁盘、解码、扰动和系统定时精度，不能将这组数据视作达到目标负载。
3. 按产线节拍制定验收条件。例如要求无丢帧且 P95 不超过一个周期，则 30 FPS 预算约 33.33 ms，60 FPS 约 16.67 ms。实际还要为相机、通信和剔除机构预留时间。对最后通过和首次失败的帧率区间细分复测，持续运行到温度稳定。满足所有条件的最高实测供帧率才可作为该配置的持续工作点。
4. 绘制实际供帧率对吞吐量、P95、丢帧率的曲线。仅增大队列可能推迟丢帧并增加延迟。用同一测试集和相同种子对比干净组与扰动组，优先选择全量无丢帧模式。
5. 框数变化是敏感性指标。若需要报告真正的漏检率，应准备人工标注，按类别与 IoU 一对一匹配预测框和真值框，再计算 FN / (TP + FN)。未采集到或已丢弃的帧另列为产线覆盖损失。
