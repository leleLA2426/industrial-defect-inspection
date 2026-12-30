# 第五步（第一批）· Qt 5.12.11 桌面端界面

[样式表](../src/ui/industrial.qss) · [公共工具](../src/ui/UiKit.h) · [登录框](../src/ui/LoginDialog.h) · [主窗口](../src/ui/MainWindow.h) · [实时检测页](../src/ui/LivePage.h) · [检测工作线程](../src/core/LiveInspection.h) · [良率看板页](../src/ui/StatsPage.h) · [界面测试](../tests/test_ui.cpp)

## 本批次范围与页面结构

全部界面采用纯 C++ 代码构建布局与独立 QSS 样式表（深蓝侧边栏 + 浅灰底色 + 白色圆角卡片），严格遵守 Qt 5.12.11 API 规范（`QT_CHARTS_USE_NAMESPACE`、`QString::SkipEmptyParts`、`QOverload<int>::of(...)`）。

| 模块 | 文件 | 说明 |
| --- | --- | --- |
| 样式与资源 | `src/ui/industrial.qss`、`ui_assets.qrc` | 独立 QSS 编译进 Qt 资源，由 `ui::applyStyle()` 统一加载 |
| 公共基础 | `src/ui/UiKit.{h,cpp}` | `ui::Identity` 会话封装、`ui::async()` 后台任务模板、矢量导航与状态图标 |
| 登录对话框 | `src/ui/LoginDialog.{h,cpp}` | 左侧自绘轴承装配蓝图，右侧支持正式登录、首次创建管理员和独立离线演示入口 |
| 主窗口框架 | `src/ui/MainWindow.{h,cpp}` | 左侧 6 页导航栏 + 顶部状态栏与时钟 + 右侧 `QStackedWidget`，支持退出注销重登 |
| 实时检测页 | `src/ui/LivePage.{h,cpp}`、`src/core/LiveInspection.{h,cpp}` | `QThread` 独立运行采集/推理/入库，主线程仅负责自适应缩放绘框、阈值滑条联动与实时统计 |
| 良率统计看板页 | `src/ui/StatsPage.{h,cpp}` | 4 张 KPI 汇总卡片 + Qt Charts 缺陷分布（饼图/柱状图切换）+ 近 7 日产线良率折线图 |

其余 4 个页面（虚拟模拟压测、缺陷追溯与复核、产线与任务管理、系统与日志管理）已在左侧导航和 `QStackedWidget` 中预留入口，供后续批次接入。

## 线程解耦与数据隔离

- **推理线程隔离**：`LiveInspection` 继承 `QThread`，在工作线程内独占 `DefectDetector`（ONNX Runtime 会话）、`cv::VideoCapture` 与 `DefectService`；BGR 转 RGB 后深拷贝为 `QImage` 再经 `Qt::QueuedConnection` 发回 UI 线程，避免 `cv::Mat` 生命周期悬空。通过原子标志 `pending_` 控制最多挂起 1 帧预览，防止高帧率下主线程事件队列堆积。
- **异步数据库查询**：登录验证、产线/任务列表拉取以及看板统计均通过 `ui::async()` 在 `QtConcurrent` 线程池执行，并在线程任务结束时调用 `DBManager::instance().closeCurrentThread()` 释放线程专属 `QSqlDatabase` 连接。
- **离线演示与生产隔离**：离线演示入口不签发 `Session`，不创建或读写任何数据库文件，实时检测页自动隐藏入库开关，看板页展示明确标注“离线示例数据”的独立演示数据。
- **防误入库保护**：正式登录后，仅当当前任务处于 `RUNNING`、用户具备 `Permission::Record` 权限且未手动更换模型文件时才允许勾选“保存检测记录与图像”；临时切换其他 ONNX 模型试跑时自动禁用入库。
- **Qt 5.12 SQLite 兼容修复**：`DBManager.cpp` 中的 `sql::exec()` 在 `QSQLITE` 驱动下将 `QVariant::ULongLong` 显式转为 64 位有符号整数绑定，规避 Qt 5.12 `QSQLITE` 将 `ULongLong` 退化为文本绑定导致 `?=0`（全部产线）查询恒假的问题。

## 启动方式

先按 [Windows 构建](../README.md#windows-构建) 编译 `build-desktop` 并将 Qt、OpenCV、ONNX Runtime 运行时 DLL 置于 PATH 或程序目录旁：

```powershell
# 1. 本地 SQLite 一键跑通全流程（首次登录可勾选“首次使用，创建管理员账号”，自动初始化示例产线与任务）
./build-desktop/Release/DefectInspection.exe --sqlite

# 2. 连接 MySQL 8.0（需先导入 sql/schema.sql 并配置环境变量）
$env:INSPECTION_DB_HOST = "127.0.0.1"
$env:INSPECTION_DB_PORT = "3306"
$env:INSPECTION_DB_NAME = "industrial_inspection"
$env:INSPECTION_DB_USER = "app_user"
$env:INSPECTION_DB_PASSWORD = "<your-password>"
./build-desktop/Release/DefectInspection.exe
```

## 自动化测试

`test_ui`（CTest 项 `desktop`）在无头模式（`QT_QPA_PLATFORM=offscreen`）下自动验证两条完整链路：

1. **离线演示链路**：验证 QSS 加载、空账号登录拦截、六页切换、实时检测启停与阈值滑条联动、看板饼图/柱状图切换、紧凑尺寸（`1100×720`）运行中关闭窗口安全回收线程，并断言演示模式未创建任何数据库文件。
2. **SQLite 端到端链路**：通过 `LoginDialog` 首次创建管理员并登录 → 自动加载本地示例产线与任务 → 勾选入库并运行检测（包含划痕不良件与合格件）→ 切换至良率看板并通过 `StatsService` 读回与入库件数完全一致的 KPI 与双图表。

如需本地生成各页面截图用于课程报告，可设置环境变量后运行：

```powershell
$env:QT_QPA_PLATFORM = "offscreen"
$env:QT_QPA_FONTDIR = "C:\Windows\Fonts"
$env:INSPECTION_SCREENSHOTS = "1"
./build-desktop/Release/test_ui.exe
```
