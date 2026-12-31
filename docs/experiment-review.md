# 钢材实验结果复核

第 4.3.3 节的实测结果来自 Windows x64 上的 CPU 推理，代码版本为 `787cd3b`。先按[实验说明](neu.md)准备数据并运行两个压测计划。模型由第三方训练，使用 NEU-DET 镜像的 validation 分区进行评估。原图、模型、包含本机路径的逐帧记录及个人报告均在本地保留。

| 报告位置 | 如何复核 | 重点 |
| --- | --- | --- |
| 图 4-14 检测回放 | [启动桌面端](windows.md)，进入离线演示，在实时检测页选择「NEU 钢材缺陷集」 | 核对当前文件名、类别、置信度及边框。截图只能证明界面显示了预测结果。 |
| 图 4-15 [扰动对照](results/neu-quality.png) | 在[精度表](results/neu-accuracy.csv)筛选 `class=all`，参数见[原图与扰动计划](../examples/neu.json) | 对照同一批 360 张图，四组均完整处理，避免把队列丢帧算成模型漏检。 |
| 图 4-16 [线程与输入节拍](results/neu-speed.png) | 在[性能表](results/neu-performance.csv)核对 `threads`、`target_fps`、`processed`、`dropped` 和 `p95_ms`，另见[节拍计划](../examples/neu-capacity.json) | 全量模式看实际吞吐量，限速模式看丢帧率和 P95。 |
| 表 4-6 分类别结果 | 在[精度表](results/neu-accuracy.csv)筛选 `run=cpu4`，结合[匹配算法](../tools/evaluate_neu.py)复算 | 六类明细用于求和，汇总行 `all` 仅作核对。 |

## 复算示例

- 在置信度 0.25、匹配 IoU 0.50 下，精确率为 600 ÷ (600 + 263) = 69.52%，召回率为 600 ÷ (600 + 254) = 70.26%。mAP50 为六类 AP50 的算术平均值，计算 AP 时使用从 0.001 起的候选框。
- 龟裂和轧入氧化皮的漏检框共 92 + 63 = 155 个，占 254 个漏检框的 61.02%。复核这两类时可逐图比对 XML 和预测框。
- 4 线程在 15 FPS 下的丢帧率为 101 ÷ 360 = 28.06%。降低至 8 FPS 后，本次未丢帧，P95 为 100.36 ms。延迟包含排队和检测，未计入相机传输、读图、显示及写库。每组只运行一次，长时间运行仍需单独测量。
- 入选图片均有缺陷。验证生产良率和合格品误报率还需要带标注的合格品，以及能反映实际生产分布的样本。

## 软件回归

[SQLite 测试](../tests/test_sqlite.cpp)、[MySQL 测试](../tests/test_services_mysql.cpp)和[桌面回归](../tests/test_ui.cpp)覆盖任务状态与检测保存的联动。任务暂停后应拒绝新记录，恢复运行后再验证保存。可查阅[该版本的自动化测试](https://github.com/leleLA2426/industrial-defect-inspection/actions/runs/52879210911)。自动化测试验证软件行为，模型精度和吞吐量来自上述本机实验。
