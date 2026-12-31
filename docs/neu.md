# 钢材表面检测实验

采用 [Aarun-1 发布的 YOLOv8s 模型](https://huggingface.co/Aarun-1/defect-detector-neu-det/tree/205f2c49543d2a5892a7cd78f9e7019b0ec175a7) 和 [NEU-DET 数据镜像](https://www.kaggle.com/datasets/kaustubhdikshit/neu-surface-defect-database)。模型卡标注权重为 AGPL-3.0，数据镜像许可未明确。仓库只提供下载校验入口。用于课程实验，未在实际产线验证。权重由第三方训练，本项目负责推理集成和独立测量。

先完成 Release 构建，再从仓库根目录执行以下命令。数据准备使用 Python 3.9+ 标准库和 curl，桌面端无需 Python。

```powershell
python tools/prepare_neu.py
./build-desktop/Release/DefectInspection.exe --sqlite
```

- 在登录页选择离线演示，在实时检测页将图像源切换为「NEU 钢材缺陷集」。程序按文件名播放 360 张真实钢材照片，播放一遍结束。模拟压测页也可选同名测试集。
- 如需在 SQLite 追溯，请在独立的实验产线新建任务，状态设为运行中，模型路径填 `models/neu-steel.onnx`，阈值 0.25 和 0.45。选择该任务和测试集，然后勾选保存。专用测试集选项禁用 MySQL 写入。使用普通目录回放时需自行隔离测试库。
- 输入为 1×3×640×640 FP32，输出为 1×10×8400。类别依次为龟裂、夹杂、斑块、麻点、轧入氧化皮、划痕。更换其他模型时必须同步检查标签顺序、输出布局与阈值。
- 按模型卡划分，使用镜像 validation 作为测试分区，训练分区不参与测量。逐图按同名 XML 配对，每类 60 图，合计 854 个框，忽略孤立的 crazing_240.xml。360 张图都含缺陷，不能据此估算真实产线良率或无缺陷样本误报率。内置轴承仍是软件测试探针。

## 复现实验

以下两个计划各自生成一个带随机后缀的报告目录。目录内保留原始 frames.csv 与 summary.csv，包含本机路径。发布的汇总只保留模型文件名。绘图需安装 matplotlib 3.7 或更新版本以及中文字体。

```powershell
$bin = "./build-desktop/Release"
& "$bin/line_benchmark.exe" examples/neu.json
& "$bin/line_benchmark.exe" examples/neu-capacity.json
& "$bin/predict_neu.exe" examples/neu.json out/neu/predictions.tsv
python tools/test_metrics.py
python tools/evaluate_neu.py out/neu/predictions.tsv out/neu/metrics.csv
$a = (Get-ChildItem out/neu/benchmark-* -Directory | Sort-Object LastWriteTime -Descending | Select-Object -First 1).FullName
$b = (Get-ChildItem out/neu-capacity/benchmark-* -Directory | Sort-Object LastWriteTime -Descending | Select-Object -First 1).FullName
python tools/plot_neu.py out/neu/metrics.csv $a $b
```

## 指标定义与结果

在 i9-13900HX、Windows x64、Qt 5.12.11、OpenCV 4.12.0 和 ONNX Runtime 1.23.2 CPU 上运行。每工况 360 帧，预热 5 帧，队列容量 2，随机种子 42。全量模式阻塞生产者，不丢帧。实时模式满队列时丢弃新帧。平均与 P95 延迟从入队到推理结束，含排队，不含读图、界面、数据库与相机。每个配置只跑一轮，测试期间机器还运行了开发工具，数据仅代表本机该次负载。

精度实验用同一个 C++ 引擎和原始 200×200 图像，按文件名顺序全量重放。NMS IoU 为 0.45，固定工作点置信度为 0.25，匹配 IoU 至少 0.50。同图同类按分数降序分配尚未匹配、IoU 最大的真值。VOC 坐标按从 1 起计的闭区间处理，24 个 difficult 框均保留。P/R 按框微平均。AP 从 0.001 开始保留候选，采用 101 点插值，按类别等权平均。mAP50–95 取 0.50 至 0.95、步长 0.05 的十档均值。该评估使用本项目整数框与自定义匹配口径，不与其他评估器直接对标。

原图 863 个预测框中 600 个匹配成功，另有 263 个误检框和 254 个漏检框。斑块召回率 91.19%，龟裂仅 43.21%。加噪和模糊分别使召回率降至 15.93% 和 18.97%。这些是合成扰动的敏感性结果，不能推断具体工厂的噪声分布。

![原图和扰动对照](results/neu-quality.png)

4 线程在 8 FPS 下处理了全部 360 帧，P95 为 100.36 ms，低于 125 ms 的帧周期。15、30、60 FPS 下分别丢弃 101、241、302 帧。可将 8 FPS 作为本机试运行起点，长时间运行、写盘和真实相机仍需单独验证。

![吞吐量和丢帧率](results/neu-speed.png)

[每类精度](results/neu-accuracy.csv) · [全部工况与计时](results/neu-performance.csv)
