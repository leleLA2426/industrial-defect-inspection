# 基于 Qt 和 ONNX Runtime 的工业零部件缺陷检测与管理系统

[真实钢材检测实验与数据准备](docs/neu.md) 支持在实时检测与模拟压测页面直接选择 NEU-DET 和已训练的 YOLOv8s。

[中文使用说明书](docs/user-guide.md) · [Windows 打包与启动](docs/windows.md) · [报告图表来源与指标复核](docs/experiment-review.md)

[![构建和数据库验证](https://github.com/leleLA2426/industrial-defect-inspection/actions/workflows/check.yml/badge.svg)](https://github.com/leleLA2426/industrial-defect-inspection/actions/workflows/check.yml)

本科软件工程实践项目。当前已完成全部核心工程模块：MySQL 8.0 / SQLite 建表脚本、[单图推理引擎](docs/detector.md)、[双线程虚拟产线压测](docs/simulator.md)、[数据库与三层业务服务](docs/services.md)、[Qt 5.12 桌面端完整六页界面](docs/desktop.md) 以及 [Qt Test 单元测试与端到端集成测试报告](docs/testing.md)。

## 工程目录

```text
industrial-defect-inspection/
├── CMakeLists.txt          构建入口与依赖路径
├── README.md
├── src/
│   ├── main.cpp            应用入口、依赖自检与登录循环
│   ├── ui/                 展示层，Qt Widgets 窗口、独立 QSS 与 Qt Charts 看板
│   │   ├── industrial.qss       现代工业浅色/深蓝样式表
│   │   ├── UiKit.h / .cpp       会话封装、异步任务模板与矢量图标
│   │   ├── LoginDialog.h/.cpp   登录、首次管理员初始化与离线演示入口
│   │   ├── MainWindow.h/.cpp    左侧六页导航栏与 QStackedWidget 主框架
│   │   ├── LivePage.h / .cpp    实时检测画布、阈值联动与实时指标
│   │   ├── SimulatePage.h/.cpp  虚拟工况扰动预览、压测对比表与 CSV 导出
│   │   ├── DefectPage.h/.cpp    缺陷记录筛选、标注图预览与人工复核
│   │   ├── StatsPage.h / .cpp   良率统计看板（饼图/柱状图与近 7 日折线图）
│   │   ├── TaskPage.h / .cpp    产线与检测任务配置、阈值及状态流转
│   │   ├── SystemPage.h/.cpp    用户管理（仅管理员）、告警记录与审计日志
│   │   └── SamplePart.h/.cpp    内置轴承样件生成器
│   ├── core/               Service 层，检测、复核、告警及推理线程
│   │   ├── DefectDetector.h
│   │   ├── DefectDetector.cpp
│   │   ├── LiveInspection.h     实时检测 QThread 工作线程
│   │   ├── UserService.h        身份认证、权限与用户管理
│   │   ├── DefectService.h      异步入库、分页与复核
│   │   └── ModuleServices.h     任务、报表、告警与日志接口
│   ├── dao/                DAO 层，Qt SQL 数据库连接与参数化查询
│   ├── model/              各层传递的 C++ 数据结构
│   └── simulator/          双线程虚拟产线、配置读取和 CSV 统计
├── examples/               可运行的工况示例和工业模型配置模板
├── models/                 本地 ONNX 模型，模型权重不入库
├── sql/
│   ├── schema.sql          六张业务表、约束和索引（MySQL 8.0）
│   ├── sqlite.sql          本地文件模式建表脚本（Qt 5.12 SQLite）
│   └── seed.sql            测试库样例
├── docs/er.md              Mermaid E-R 图源码
├── docs/detector.md        推理接口、模型格式与性能说明
├── docs/simulator.md       模拟器执行方法与边缘设备压测方案
├── docs/services.md        连接配置、角色权限、事务和业务接口
├── docs/desktop.md         桌面端界面架构、线程解耦与启动说明
├── docs/testing.md         Qt Test 单元/集成测试与课程报告 4.3 节测试用例表
├── tests/
│   ├── main_test.cpp       单图命令行示例
│   ├── test_detector.cpp   推理回归测试
│   ├── test_simulator.cpp  扰动、过载、取消和统计测试
│   ├── test_service_units.cpp   密码、权限和事务测试
│   ├── test_services_mysql.cpp  隔离 MySQL 8.0 集成测试
│   ├── test_sqlite.cpp     本地 SQLite 认证、入库、复核与统计测试
│   ├── test_ui.cpp         桌面端离线演示与 SQLite 端到端界面测试
│   ├── qtest_units.cpp     Qt Test 单元测试（登录认证、NMS 边界、缺陷 DAO）
│   ├── qtest_integration.cpp Qt Test 端到端集成测试（推图→推理→告警→入库→看板）
│   ├── fixtures/           小型 ONNX 测试图与演示样件模型
│   └── check_schema.sh     数据库正反例测试
└── .github/workflows/check.yml
```

UI 调用 Service，Service 通过 DAO 读写数据库。虚拟产线在 `QThread::run()` 中创建并使用推理会话，另由相机线程向限长队列提交图像。UI 可连接 `finished` 信号读取报告。

DAO 在使用连接的线程内创建、使用和释放专属 `QSqlDatabase` 连接。所有外部输入值通过 `QSqlQuery::prepare()` 和 `addBindValue()` 绑定。排序和筛选字段由固定 SQL 指定。数据库连接参数从本机环境变量读取。密码派生使用 系统 BCrypt（Windows）或 OpenSSL（Linux）。

## Windows 构建

安装 CMake 3.16 或更高版本，具体下限还取决于所选的 Qt 和生成器。使用 Visual Studio 2022 生成器需要 CMake 3.21 或更高版本。安装 Qt 5.12.11 Widgets、Charts、SQL、Concurrent、OpenCV 4.x（core、imgproc、imgcodecs、dnn、videoio）和 ONNX Runtime C++ SDK。示例选用 x64 CPU 版。

| CMake 缓存变量 | 需要指向的位置 |
| --- | --- |
| `QT_ROOT` | 当前编译器对应的 Qt 套件目录，内含 `lib/cmake/Qt5`。使用 Qt Creator 已配置的 Kit 时可省略 |
| `OpenCV_DIR` | 含 `OpenCVConfig.cmake` 的目录 |
| `ONNXRUNTIME_ROOT` | 含 `include/onnxruntime_cxx_api.h` 和 `lib` 的 SDK 根目录 |
| `ONNXRUNTIME_INCLUDE_DIR`、`ONNXRUNTIME_LIBRARY`、`ONNXRUNTIME_DLL` | 非标准布局时分别指定头文件目录、导入库文件、运行时 DLL 文件 |

以下命令在项目根目录的 PowerShell 中执行。请把示例路径换成本机安装目录。不同编译器分别使用独立的构建目录，更换 SDK 后重新配置干净的构建目录。

### MSVC x64

```powershell
$qt = "D:/Qt/5.12.11/msvc2017_64"
$cv = "D:/opencv/build/x64/vc16"
$ort = "D:/sdk/onnxruntime-win-x64-1.23.2"
cmake -S . -B build-msvc -G "Visual Studio 17 2022" -A x64 `
  "-DQT_ROOT=$qt" "-DOpenCV_DIR=$cv/lib" "-DONNXRUNTIME_ROOT=$ort"
cmake --build build-msvc --config Release
$env:Path = "$qt/bin;$cv/bin;$ort/lib;$env:Path"
ctest --test-dir build-msvc -C Release --output-on-failure
./build-msvc/Release/DefectInspection.exe --sqlite
```

### MinGW x64

以下为路径示例。旧版 GCC 7 缺少标准 C++17 filesystem，需改用支持该标准库的匹配套件或选用上面的 MSVC 配置。使用 Qt 套件配套的 MinGW，以及用兼容 MinGW 工具链构建的 OpenCV。ONNX Runtime 需要可供 MinGW 链接的导入库和匹配的 DLL。可用 `-DONNXRUNTIME_LIBRARY=.../libonnxruntime.dll.a` 指定文件。不要直接混用 MSVC 的 OpenCV C++ 库。

```powershell
$qt = "D:/Qt/5.12.11/mingw73_64"
$cv = "D:/sdk/opencv-mingw/install"
$ort = "D:/sdk/onnxruntime-mingw"
$env:Path = "D:/Qt/Tools/mingw730_64/bin;$qt/bin;$cv/bin;$ort/bin;$env:Path"
cmake -S . -B build-mingw -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release `
  "-DQT_ROOT=$qt" "-DOpenCV_DIR=$cv/lib/cmake/opencv4" "-DONNXRUNTIME_ROOT=$ort"
cmake --build build-mingw --parallel 4
ctest --test-dir build-mingw --output-on-failure
./build-mingw/DefectInspection.exe
```

- CMake 找到 `onnxruntime.dll` 后会将其复制到程序旁。以上命令通过当前终端的 PATH 查找 Qt、OpenCV 等依赖。Debug 构建要配套相应的调试库。
- `Qt5::Sql` 提供 SQL 接口。访问 MySQL 还需同版本、同编译器、同位数的 QMYSQL 插件（Release 下通常为 `plugins/sqldrivers/qsqlmysql.dll`），并让系统能找到该插件依赖的 MySQL 客户端 DLL。可设置 `$env:QT_DEBUG_PLUGINS = "1"` 排查加载失败。
- 自检调用 Qt Charts、OpenCV、ONNX Runtime，并实例化配置的驱动（默认 QMYSQL），不连接真实数据库。CMake 3.16 至 3.19 请先进入构建目录，运行 `ctest --output-on-failure`，多配置生成器加 `-C Release`。

## 初始化 MySQL

使用 **MySQL 8.0.17 或更高的 8.0 版本**，以支持 JSON Schema 校验和强制执行 CHECK。请使用具有建库建表权限的开发账号。测试数据只在空的测试库中导入一次。以下路径相对项目根目录。

```powershell
mysql --default-character-set=utf8mb4 -u root -p -e "source sql/schema.sql"
mysql --default-character-set=utf8mb4 -u root -p -e "source sql/seed.sql"
```

[建表脚本](sql/schema.sql) 创建 `industrial_inspection`，再次执行不会删除已有数据，也不会修改旧版表结构。[测试脚本](sql/seed.sql) 在一个事务内插入固定 ID，避免重复导入。四个示例用户均禁用且没有密码，其中一个已逻辑删除。启用登录前需要单独设置密码哈希。测试用图片和模型路径仅作示例。

[查看完整 E-R 图和 Mermaid 代码](docs/er.md)。时间统一按 UTC 写入，业务连接初始化时设置会话时区为 `+00:00`，UI 展示时再转为本地时间。

### 检测记录与良率

- 一件零件对应一条记录，在同一任务内以 `sample_no` 唯一标识。合格件也写入，`bbox_json` 为 `[]`。
- 检测框按置信度降序写入。每个框包含 `label`、`score`、`x`、`y`、`w`、`h`。坐标基于原图左上角，宽高为正整数。Service 负责排序和检查图像边界。MySQL 自动生成 `is_defective`、`defect_class`、`confidence`，DAO 插入时省略这三列。
- 实时告警使用模型原判。取同一任务最近 N 件，满窗口后良率严格低于阈值触发低良率告警。连续不合格件数达到阈值触发连续缺陷告警。复核结果单独保留。样例为已写入的告警记录，触发逻辑留给后续 Service 层实现。

以下查询在样例库返回总计 5 件、合格 2 件、良率 40.00%。第 4 件含两个缺陷框，仍只计一件。第 3 至 5 件连续不合格，第 5 件同时满足两种告警条件。

```sql
SELECT COUNT(*) AS total_parts, SUM(1 - is_defective) AS passed_parts,
       ROUND(100 * AVG(1 - is_defective), 2) AS yield_percent
FROM industrial_inspection.defect_record
WHERE task_id = 1;
```

每一步完成后提交并推送到 GitHub。仓库在每次推送时使用 Ubuntu 编译和自检，另在隔离的 MySQL 8.0 容器内导入脚本并执行 [数据库测试](tests/check_schema.sh)。
