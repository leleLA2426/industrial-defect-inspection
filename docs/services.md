# 第四步 · 数据访问与业务服务

[连接管理](../src/dao/DBManager.h) · [数据结构](../src/model/BusinessTypes.h) · [用户服务](../src/core/UserService.h) · [检测服务](../src/core/DefectService.h) · [其他业务接口](../src/core/ModuleServices.h) · [核心 SQL](../src/dao/ModuleSql.h)

## 本阶段可调用的功能

| 组件 | 范围 |
| --- | --- |
| DBManager | 单例配置、QMYSQL / QSQLITE 线程独立连接、参数绑定、事务提交与异常回滚 |
| UserService | 首次创建管理员、登录、按 ID 或分页查询、创建、更新、重置密码、逻辑删除、权限校验 |
| DefectService | 限长异步写入、时间与产线和任意缺陷类别联合筛选、分页、人工复核 |
| TaskService | 产线列表/新建/编辑（停用）、任务列表/新建/草稿编辑/状态流转、阈值修改及变更审计 |
| StatsService | 按时间范围和产线汇总件数、有效框分布和每日良率 |
| AlertService | AlertDao 随检测事务自动写入告警；提供待推送/历史列表查询与已处理/失败状态回写 |
| LogService | LogDao 接入登录、用户变更、产线/任务/阈值调整、复核及告警处理；管理员通过分页入口查询 |

所有核心业务服务均已实现并接入桌面端界面与 SQLite / MySQL 8.0 集成测试。

## 构建和连接

默认驱动为 QMYSQL。可在配置时加 `-DINSPECTION_SQLITE=ON`，或在启动前设置 `$env:INSPECTION_DB_DRIVER="QSQLITE"`。环境变量优先于构建默认值。可用 `INSPECTION_SQLITE_PATH` 指定文件，默认使用应用本地数据目录下的 inspection.sqlite。首次连接自动运行 [本地建表脚本](../sql/sqlite.sql)，首次创建管理员时附带本地示例任务。每个线程单独打开同一文件，启用外键和 WAL。为兼容旧 SQLite，写记录的同一事务维护 defect_box 类型索引。两套库各自独立，切换驱动不迁移数据。

`BUILD_SERVICES` 默认跟随 `BUILD_GUI`。单独构建本层可用以下命令。保留项目原有 OpenCV 和 ONNX Runtime 配置，安装 Qt 5.12.11 Core、Sql 及对应的 SQL 驱动。Linux 另需 libssl-dev。

```powershell
cmake -S . -B build-services -G "Visual Studio 17 2022" -A x64 `
  -DBUILD_GUI=OFF -DBUILD_SIMULATOR=OFF -DBUILD_SERVICES=ON `
  "-DQT_ROOT=$qt" "-DOpenCV_DIR=$cv/lib" "-DONNXRUNTIME_ROOT=$ort"
cmake --build build-services --config Release
ctest --test-dir build-services -C Release --output-on-failure
```

沿用 [schema.sql](../sql/schema.sql)，无需重建表。连接参数通过运行进程的环境变量传入。勿把数据库凭据提交到仓库。

| 变量 | 默认值 |
| --- | --- |
| INSPECTION_DB_HOST | 127.0.0.1 |
| INSPECTION_DB_PORT | 3306 |
| INSPECTION_DB_NAME | industrial_inspection |
| INSPECTION_DB_USER | 必填，建议使用专用应用账号 |
| INSPECTION_DB_PASSWORD | 从本机秘密配置注入 |

在创建 QCoreApplication 或 QApplication 后、启动工作线程前调用一次 `DBManager::instance().configure(DBConfig::fromEnvironment())`。每个线程首次访问时创建独立命名连接，设置 UTC 时区和 utf8mb4。不要将 QSqlDatabase、QSqlQuery 传给其他线程。工作线程结束时会清理连接。主线程应在查询和服务析构后、应用对象析构前调用 `DBManager::instance().closeCurrentThread()`。

## 用户与权限

初次部署在受信任的初始化流程中调用 `users.bootstrapAdmin(username, displayName, password)`，凭据由操作者输入。首次管理员使用新用户名。种子用户均已禁用，不提供默认密码。若已有设置过密码的管理员，初始化会拒绝再次执行。

每个账号使用独立的 16 字节随机盐，采用 Windows BCrypt 或 OpenSSL 计算 PBKDF2-HMAC-SHA256，参数参考 [OWASP Password Storage Cheat Sheet](https://cheatsheetseries.owasp.org/cheatsheets/Password_Storage_Cheat_Sheet.html)。`password_hash` 存储 `pbkdf2-sha256$600000$盐的十六进制$32字节派生值的十六进制`。密码及哈希均不进入 UI 返回对象或操作日志。

| 操作 | 管理员 | 质检员 | 产线主管 |
| --- | --- | --- | --- |
| 检测记录读取 | 允许 | 允许 | 允许 |
| 检测入库、人工复核 | 允许 | 允许 | 禁止 |
| 管理产线与任务阈值 | 允许 | 禁止 | 允许 |
| 管理用户、查看审计 | 允许 | 禁止 | 禁止 |

这是本阶段选定的角色分工，集中在 `UserService::allows`。当前按角色授权，不按主管所管辖的产线隔离。会话只在进程内传递，不可由 UI 自行指定用户 ID。每次业务操作在事务中重查启用状态、角色及密码版本。重置密码使旧会话失效，禁止当前管理员删除、禁用或降级自己。

## 从推理线程提交结果

以下代码片段中的 `username`、`password`、`taskId`、`sampleNo`、`imagePath`、`capturedAt`、`detections` 和 `metrics` 来自调用方。服务实例应跨帧复用，登录和同步查询放在后台线程执行。

```cpp
UserService users;
auto actor = users.login(username, password);
if (!actor) throw std::runtime_error("登录失败");

DefectService records(256);
DefectInput data;
data.taskId = taskId;
data.sampleNo = sampleNo;
data.imagePath = imagePath;
data.detectedAt = capturedAt;
data.inferenceMs = metrics.inferenceMs;
data.detections = std::move(detections);
auto pending = records.saveAsync(*actor, std::move(data));
// 将 future 交给后台结果处理逻辑。仅在需要确认落库时等待。
const Id recordId = pending.get();
```

- `saveAsync` 复制会话并接收检测数据所有权，不保存相机图像。队列满时立即抛异常，调用方应保留待重试样本或暂停输入。SQL 失败经 `future.get()` 上报。销毁服务会排空已接收的任务，不应在 UI 线程逐帧创建或销毁该服务。
- 同一任务按递增的采集序号提交。允许序号跳跃，拒绝重复和迟到的旧帧。没有缺陷也要入库，空数组对应合格件。不同线程的事务通过任务行锁串行处理，不能用多个乱序写入者替代按序提交。
- 整件检测记录与告警共用事务。最近 N 件原判良率低于阈值时，每个满足条件的窗口写入一条低良率告警。连续不合格达到 K 件时每段只触发一次。跳过的采集序号没有检测结论，窗口按实际入库顺序计算。复核不反向修改已经发生的告警。
- `DefectFilter` 的时间条件是左闭右开区间，按 UTC 传入。未设置则不限。页码从 1 开始，每页 1 到 200 条，按检测时间和 ID 倒序。类别过滤在整个框数组中精确匹配。误报默认隐藏，设置 `includeFalsePositives=true` 可追溯。
- `review(actor,id,Review::Confirm,note)` 确认原判缺陷，`FalsePositive` 剔除误报，`Missed` 标记原判合格件的漏检。仅允许首次提交成功。复核和审计处于同一事务，原图和原始框始终保留。用户删除为逻辑删除，未开放检测记录物理删除。

## 其余模块 SQL 约定

[ModuleSql.h](../src/dao/ModuleSql.h) 中的语句由 `sql::exec(db, statement, params)` 执行。SQL 片段固定，参数按问号顺序绑定。

- 产线与任务配置使用 Lines、AddLine、EditLine、Tasks、AddTask 和 EditDraft。任务新建时保存模型路径与置信度、NMS、良率、窗口及连续阈值。TaskStatus 绑定新状态、任务 ID 和预期旧状态。
- [阈值变更](../src/core/TaskThresholds.cpp) 按任务行锁定、更新、读回实际精度、写入前后快照的顺序执行。调用方应在阈值更新后同步调整推理引擎配置。
- Totals、Daily、Categories 都接受 `{sql::utc(from), sql::utc(until), lineId, lineId}`，0 表示全部产线。总数和每日良率按件计算，误报计入良品、漏检计入不良。类别占比按未被剔除的检测框计算，没有类别的漏检不会被虚构成某一类别。比例为 0 到 1，UI 再转换为百分数。
- 告警通过 Pending、MarkSent、MarkFailed 按待推送状态更新，发送失败的错误文本应先脱敏。AuditPage 绑定起始时间、结束时间、页长、偏移量。写入由业务事务调用 [LogDao](../src/dao/LogDao.cpp)。

## 测试边界

[单元测试](../tests/test_service_units.cpp) 覆盖密码、权限和 Qt 参数绑定，若安装 QSQLITE 则使用内存库检查事务回滚。[集成测试](../tests/test_services_mysql.cpp) 会写入用户、复核及检测记录，仅在一次性 MySQL 8.0 库中导入 schema.sql 与 seed.sql 后运行。只有显式设置 `INSPECTION_TEST_FIXTURES=1` 才会执行，普通本地 CTest 会跳过该项。GitHub Actions 会启动专用容器并运行该测试。
