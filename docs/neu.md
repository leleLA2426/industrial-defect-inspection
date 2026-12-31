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
