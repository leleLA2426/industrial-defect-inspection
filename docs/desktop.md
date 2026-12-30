# 第五步 · Qt 5.12.11 桌面端完整六页实现

[样式表](../src/ui/industrial.qss) · [公共工具](../src/ui/UiKit.h) · [登录框](../src/ui/LoginDialog.h) · [主窗口](../src/ui/MainWindow.h) · [实时检测页](../src/ui/LivePage.h) · [检测工作线程](../src/core/LiveInspection.h) · [虚拟模拟压测页](../src/ui/SimulatePage.h) · [缺陷追溯复核页](../src/ui/DefectPage.h) · [良率统计看板页](../src/ui/StatsPage.h) · [产线任务管理页](../src/ui/TaskPage.h) · [系统日志管理页](../src/ui/SystemPage.h) · [界面测试](../tests/test_ui.cpp)

## 页面总览与三层解耦

全部界面采用纯 C++ 代码构建布局与独立 QSS 样式表（深蓝侧边栏 + 浅灰底色 + 白色圆角卡片），严格遵循 Qt 5.12.11 API 规范（`QT_CHARTS_USE_NAMESPACE`、`QString::SkipEmptyParts`、`QOverload<int>::of(...)`）。

| 页面 / 模块 | 文件 | 核心能力 |
| --- | --- | --- |
| 样式与公共基础 | `industrial.qss`、`ui_assets.qrc`、`UiKit.{h,cpp}` | 统一工业浅色/深蓝视觉规范、`ui::Identity` 会话、异步模板 `ui::async()`、矢量图标 |
| 登录对话框 | `LoginDialog.{h,cpp}` | 轴承装配蓝图封面、正式认证、首次创建管理员、独立离线演示入口 |
| 主窗口框架 | `MainWindow.{h,cpp}` | 左侧 6 页导航栏 + 顶部状态栏与时钟 + 右侧 `QStackedWidget`，支持退出重登 |
| 1. 实时检测页 | `LivePage.{h,cpp}`、`LiveInspection.{h,cpp}` | `QThread` 独立采集/推理/入库，自适应缩放绘框、阈值滑条实时联动、FPS/耗时指标 |
| 2. 虚拟模拟压测页 | `SimulatePage.{h,cpp}` | 复用 `VirtualLineSimulator` 双线程产线，支持噪声/光照/运动模糊实时预览、帧率压测对比表与一键导出 CSV |
| 3. 缺陷追溯与复核页 | `DefectPage.{h,cpp}` | `QTableView` 分页筛选（产线/类别/UTC日期/误报开关）、右侧原图+JSON框叠加预览、确认缺陷/标记误报/标记漏检 |
| 4. 良率统计看板页 | `StatsPage.{h,cpp}` | 4 张 KPI 卡片 + Qt Charts 各类型缺陷分布（环形饼图/柱状图切换）+ 近 7 日产线良率折线图（含 95% 目标线） |
| 5. 产线与任务管理页 | `TaskPage.{h,cpp}` | 产线增改停用、任务新建/草稿编辑/阈值调整与状态流转（草稿→运行→暂停→结束），非主管/管理员自动只读 |
| 6. 系统与日志管理页 | `SystemPage.{h,cpp}` | **用户管理（仅管理员可见）**、告警记录筛选与标记已处理、操作审计日志分页查询（仅管理员可见） |

## 关键工程设计

- **推理线程隔离**：`LiveInspection` 与 `VirtualLineSimulator` 均继承 `QThread`，工作线程独占 ONNX Runtime 会话与图像采集；`LiveInspection` 通过原子标志 `pending_` 限制最多挂起 1 帧预览，窗口运行中关闭或注销时自动等待工作线程安全回收。
- **按线程管理数据库连接**：所有登录、列表查询、复核、配置修改和统计读取均经 `ui::async()` 在后台线程执行，结束时自动释放当前线程的 `QSqlDatabase` 连接。
- **离线演示与生产隔离**：离线演示入口不签发 `Session`，绝不创建或写入数据库文件；实时检测页隐藏入库开关，看板/复核/任务/告警均使用独立内存示例数据。
- **角色权限与防误入库**：
  - 管理员：全部功能（含用户管理、操作审计日志）；
  - 产线主管：产线/任务/阈值管理、告警处理、只读查看记录与看板；
  - 质检员：实时检测入库、缺陷人工复核、模拟压测、看板与告警查看（隐藏用户管理，产线与任务页只读）。
- **Qt 5.12 SQLite 兼容**：`DBManager.cpp` 的 `sql::exec()` 对 `QSQLITE` 显式将 `quint64`（`QVariant::ULongLong`）转为 64 位有符号整数绑定，并在 `AlertService::list()` 中将空筛选转为非空字符串 `QStringLiteral("")`，保证 MySQL 8.0 与 Qt 5.12 SQLite 行为一致。

## 启动方式

```powershell
# 1. 本地 SQLite 一键启动（首次登录可勾选“首次使用，创建管理员账号”，自动初始化示例产线与任务）
./build-desktop/Release/DefectInspection.exe --sqlite

# 2. 连接 MySQL 8.0（需先导入 sql/schema.sql 并配置环境变量）
$env:INSPECTION_DB_HOST = "127.0.0.1"
$env:INSPECTION_DB_PORT = "3306"
$env:INSPECTION_DB_NAME = "industrial_inspection"
$env:INSPECTION_DB_USER = "app_user"
$env:INSPECTION_DB_PASSWORD = "<your-password>"
./build-desktop/Release/DefectInspection.exe
```

## 自动化验证

`test_ui`（CTest `desktop`）在无头模式（`QT_QPA_PLATFORM=offscreen`）下自动验证三条完整链路：

1. **离线演示链路**：覆盖 QSS、空账号拦截、实时检测启停与阈值联动、看板饼图/柱状图切换、虚拟压测运行与 CSV 导出、演示复核、非管理员隐藏用户管理，并断言零数据库文件生成。
2. **SQLite 管理员全链路**：首次创建管理员登录 → 实时检测落库 → 看板读回真实统计 → 缺陷追溯筛选划痕并标记误报 → 回看板校验良品+1/不良-1 → 新增产线与任务并启动 → 新建质检员账号 → 处理实时触发的告警 → 校验操作审计日志。
3. **SQLite 质检员权限隔离链路**：使用新建的质检员账号登录 → 断言系统页仅 2 个标签页（隐藏用户管理、审计页受限提示）且产线/任务页保存按钮禁用。

本地导出全部界面截图用于课程报告：

```powershell
$env:QT_QPA_PLATFORM = "offscreen"
$env:QT_QPA_FONTDIR = "C:\Windows\Fonts"
$env:INSPECTION_SCREENSHOTS = "1"
./build-desktop/Release/test_ui.exe
```
