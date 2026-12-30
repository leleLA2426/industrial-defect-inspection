# DefectDetector 单图推理

[接口](../src/core/DefectDetector.h) · [实现](../src/core/DefectDetector.cpp) · [完整单图程序](../tests/main_test.cpp) · [回归测试](../tests/test_detector.cpp)

## Windows 上独立构建

以下命令在项目根目录的 PowerShell 中执行。示例采用 MSVC 2022 x64、OpenCV 4.x 和 ONNX Runtime 1.23.2 CPU，按实际安装位置替换路径。纯 C++ 目标不需要 Qt 或数据库。

```powershell
$cv = "D:/opencv/build/x64/vc16"
$ort = "D:/sdk/onnxruntime-win-x64-1.23.2"
$env:Path = "$cv/bin;$ort/lib;$env:Path"
cmake -S . -B build-detector -G "Visual Studio 17 2022" -A x64 `
  -DBUILD_GUI=OFF "-DOpenCV_DIR=$cv/lib" "-DONNXRUNTIME_ROOT=$ort"
cmake --build build-detector --config Release
ctest --test-dir build-detector -C Release --output-on-failure
```

测试会生成 `build-detector/fixture.png` 和 `build-detector/marked.png`。也可以单独运行以下命令，模型和图片路径后依次传入输出文件和所有类别名。输出请使用新路径，避免覆盖原图。

```powershell
./build-detector/Release/main_test.exe tests/fixtures/v8.onnx build-detector/fixture.png build-detector/example.png scratch dent
```

使用训练好的 YOLOv8 模型时，类别数量和顺序必须与训练集对应。以下示例假设类别 0、1、2 依次为划痕、凹坑和裂纹。实际模型和样图由使用者提供。

```powershell
./build-detector/Release/main_test.exe models/bearing.onnx data/L01/001.jpg result.png scratch dent crack
```

## 模型约定

输入是单张 BGR、8 位、三通道图像。检测器等比缩放，居中补灰色 114，再转换为 RGB、除以 255、展开成 FP32 NCHW 张量。静态宽高从模型读取，动态维度使用 `dynamicInputSize`，默认 640 × 640。动态模型所选宽高仍须满足模型自身的步长要求。

| 配置 | 单输出 FP32 形状 | 置信度 |
| --- | --- | --- |
| `YoloFormat::V8`（默认） | `[1,4+C,N]` | 最大类别概率 |
| `YoloFormat::V8Rows` | `[1,N,4+C]` | 最大类别概率 |
| `YoloFormat::V5` | `[1,N,5+C]` | 目标存在概率 × 最大类别概率 |

C 表示类别数，N 表示候选框数。坐标为输入像素单位的 `cx,cy,w,h`。只支持已解码的概率及未经 NMS 的检测头。导出时关闭内置 NMS。分割、姿态、多输出、旋转框、原始 logits 和端到端 `xyxy,score,classId` 均不在本接口范围。某些不同语义的输出具有相同形状，调用方需确认格式。

每个候选只取一个最高分类分数。过滤低分和无效框后，扣除左、上补边并按实际缩放比例还原坐标，裁剪到原图。按置信度降序做同类贪心 NMS，IoU 严格大于阈值才抑制。保留框向外取整为 `cv::Rect`。绘图函数原地修改图像，OpenCV 内置字体适合 ASCII 标签，中文名称可留到 Qt 展示层绘制。

## 会话与线程

```cpp
DetectorConfig cfg;
cfg.classNames = {"scratch", "dent"};
cfg.confidenceThreshold = 0.50f;
cfg.nmsThreshold = 0.45f;
cfg.intraOpNumThreads = 2;
cfg.format = YoloFormat::V8;
// 若已安装 GPU 版 ONNX Runtime 和匹配的 CUDA、cuDNN，可启用以下两行。
// cfg.provider = ExecutionProvider::CUDA;
// cfg.cudaDeviceId = 0;
DefectDetector engine;
engine.loadModel(modelPath, cfg);
InferenceMetrics elapsed;
auto detections = engine.detect(bgr, elapsed);
```

模型加载时复制配置。修改模型、执行器或阈值后重新调用 `loadModel`。若加载失败，旧会话仍可使用。请求 CUDA 但运行库未包含该执行器时会报错。CUDA 模式仍使用 CPU 完成图像处理及 NMS。

一个实例复用一组输入缓冲区。将加载和检测放在同一个工作线程内串行执行，避免并发调用。后续 Qt 适配层通过 `QThread` 运行工作对象，在线程入口捕获 `std::exception`，以队列信号传递结果或错误。调用方要确保推理期间原图不会被采集端改写。

## 验证范围与 CPU 边缘端性能

测试目录的三个微型 ONNX 图仅用于回归验证。`v8.onnx` 读取预处理张量中的 R、G、B 及补边像素作为部分候选分数，构造同类重叠框、异类重叠框及越界框。`v5.onnx` 和 `v8_rows.onnx` 使用动态输入和固定输出验证解码。测试不包含工业训练权重，不能用它们测算真实准确率或吞吐量。

- `preprocessMs` 包括缩放、补边、颜色与布局转换和张量封装。高分辨率相机输入会增加访存及缩放负担，降低输入尺寸可能损失细小裂纹。
- `inferenceMs` 计量同步 `Session::Run`。CPU 卷积计算、内存带宽及线程竞争会限制帧率。应测试不同线程数和模型规格，多路相机要控制总并行度。
- `postprocessMs` 包括遍历 N×C 个类别分数、坐标还原和 NMS。过滤后有 K 个候选时，最坏需要 O(K²) 次框比较。提高阈值可减少候选，但可能增加漏检。
- 三项均不含模型加载、相机采集、图像读写、标注或数据库写入。实际部署应预热后使用代表性工件，分别测量各阶段及端到端延迟的中位数和 P95，并同时检查漏检率。
