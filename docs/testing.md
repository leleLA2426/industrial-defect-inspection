# 第六步 · 单元测试、集成测试与测试报告（第 4.3 节）

[Qt Test 单元测试源码](../tests/qtest_units.cpp) · [Qt Test 端到端集成测试源码](../tests/qtest_integration.cpp) · [NMS 算法实现](../src/core/DefectDetector.cpp) · [CI 工作流](../.github/workflows/check.yml)

## 测试环境与执行命令

- **本机验证环境**：Windows x64、Visual Studio 2022（MSVC `/W4`）、Qt 5.12.11（Qt Test / Widgets / Charts / SQL）、OpenCV 4.12.0、ONNX Runtime 1.23.2（CPU）。
- **远端持续集成环境**：Ubuntu 24.04、GCC（`-Wall -Wextra`）、Qt 5、OpenCV 4、ONNX Runtime 1.23.2、MySQL 8.0 容器（`schema.sql` 建表后运行完整 `qtest_integration` 流水线）。

```powershell
# 运行全部 CTest（含 Qt Test 单元与集成测试）
ctest --test-dir build-desktop -C Release --output-on-failure

# 单独运行 Qt Test 并导出文本报告
./build-desktop/Release/qtest_units.exe -o qtest_units.log,txt
$env:QT_QPA_PLATFORM = "offscreen"
./build-desktop/Release/qtest_integration.exe -o qtest_integration.log,txt

# 连接真实 MySQL 8.0 运行端到端集成测试
$env:INSPECTION_TEST_FIXTURES = "1"
$env:INSPECTION_DB_HOST = "127.0.0.1"
$env:INSPECTION_DB_PORT = "3306"
$env:INSPECTION_DB_NAME = "industrial_inspection"
$env:INSPECTION_DB_USER = "ci_user"
$env:INSPECTION_DB_PASSWORD = "<your-password>"
./build-desktop/Release/qtest_integration.exe -v2
```

## 4.3 系统测试用例与测试结果报告表

### 4.3.1 单元测试用例表（`qtest_units` / `UnitTestSuite`）

| 用例编号 | 测试模块 | 前置条件 | 输入数据 | 预期结果 | 实际结果 | 是否通过 |
| --- | --- | --- | --- | --- | --- | --- |
| TC-UT-01 | 登录认证（正常登录） | 数据库已初始化管理员与已启用的质检员账号 `insp_ut` | `username="insp_ut"`，正确的随机强口令 | `UserService::login` 返回有效 `Session`，`profile()` 角色为 `Inspector`，具备 `Record` 权限且无 `ManageUsers` 权限 | 返回有效会话（`id` 与创建记录一致），角色与权限矩阵校验全部匹配（`PASS: authNormalLogin`） | 通过 |
| TC-UT-02 | 登录认证（密码错误） | 账号 `insp_ut` 已启用 | `username="insp_ut"`，错误口令（后缀追加 `_wrong`） | 拒绝登录并返回 `std::nullopt`，`operation_log` 新增一条 `action=LOGIN, result=FAILURE` 审计记录 | 返回空会话，操作审计日志精确新增 1 条 `LOGIN / FAILURE` 记录（`PASS: authWrongPassword`） | 通过 |
| TC-UT-03 | 登录认证（空输入拦截） | 认证服务已就绪 | 空账号 `""` + 空密码 `""`；纯空白账号 `"   "`；有效账号 + 空密码 `""`；创建空白用户名 `"   "` | 登录均返回 `std::nullopt` 不崩溃；`UserService::create` 对空白用户名抛出 `std::invalid_argument` | 三组空/空白登录均返回空会话，创建空白用户名抛出预期 `invalid_argument` 异常（`PASS: authEmptyInput`） | 通过 |
| TC-UT-04 | 登录认证（逻辑删除拦截） | 已创建并登录临时质检员 `to_delete`，持有旧会话 `oldSession` | 管理员调用 `UserService::remove()` 逻辑删除该账号后，用 `oldSession` 鉴权并尝试重新登录 | 逻辑删除后 `oldSession` 立即失效，重新登录返回 `std::nullopt`，`UserService::list()` 不再包含该账号 | 旧会话 `can()` 返回 `false`，重新登录返回空会话，活跃列表已过滤该用户（`PASS: authDeletedAccountBlocked`） | 通过 |
| TC-UT-05 | 登录认证（禁用与注入防御） | 已存在停用账号 `disabled_ut` 及活跃管理员 `admin_ut` | `disabled_ut` 正常口令；注入载荷 `"admin_ut' OR '1'='1"` 与 `"admin_ut'--"` | 停用账号拒绝登录；SQL 注入载荷经参数化绑定被拦截，不签发会话 | 停用账号及两组 SQL 注入载荷均返回 `std::nullopt`（`PASS: authDisabledAndSqlInjectionBlocked`） | 通过 |
| TC-UT-06 | NMS 算法（无框输入） | `DefectDetector::applyNms` 可调用 | 候选框列表 `{}`，阈值 `0.45f` | 返回空 `std::vector<DetectionResult>`，不越界、不抛异常 | 返回空数组（`size=0`），无异常（`PASS: nmsEmptyInput`） | 通过 |
| TC-UT-07 | NMS 算法（同类完全重叠去重） | `DefectDetector::applyNms` 可调用 | 同类别 `classId=0 ("scratch")` 三个坐标完全相同的框 `(100,120,60,40)`，置信度 `0.72 / 0.95 / 0.84`，阈值 `0.45f` | IoU = 1.0 > 0.45，仅保留最高置信度 `0.95` 的 1 个框 | 返回 1 个框，类别 `scratch`，置信度 `0.95`，坐标 `(100,120,60,40)`（`PASS: nmsIdenticalOverlapDedup`） | 通过 |
| TC-UT-08 | NMS 算法（跨类别重叠保留） | `DefectDetector::applyNms` 可调用 | 坐标完全相同 `(200,150,80,50)` 但不同类别的两个框：`classId=0 ("scratch", 0.88)` 与 `classId=1 ("dent", 0.92)`，阈值 `0.45f` | 跨类别不互相抑制，两个框均保留且按置信度降序输出（`dent` 在前） | 返回 2 个框，索引 0 为 `dent (0.92)`，索引 1 为 `scratch (0.88)`（`PASS: nmsDifferentClassPreserved`） | 通过 |
| TC-UT-09 | NMS 算法（阈值临界与非法值） | `DefectDetector::applyNms` 可调用 | 两个同类别部分重叠框 `[0,0,60,10]` 与 `[20,0,60,10]`（精确 IoU = 0.50），分别传入阈值 `0.50f`、`0.49f`、`-0.1f`、`1.2f` | 阈值 `0.50f` 保留 2 框（严格大于才抑制），`0.49f` 保留 1 框；超出 `[0,1]` 抛出 `std::invalid_argument` | 临界值 `0.50f` 返回 2 框、`0.49f` 返回 1 框，负值与超上限阈值均抛出 `invalid_argument`（`PASS: nmsThresholdBoundaryAndInvalidInput`） | 通过 |
| TC-UT-10 | 缺陷记录 DAO（插入与查询） | 存在产线 `LOCAL-01` 及运行中任务 `LOCAL-T01` | 插入 1 条合格件（空框 `[]`）与 1 条多缺陷件（`dent 0.93` + `scratch 0.81`），调用 `DefectDao::page` 查询 | 返回 `total=2`，按时间倒序排列，首条主类别为 `dent`、含 2 个框、状态 `PENDING`，次条状态 `NOT_REQUIRED` | 查回 `total=2`，倒序顺序、主类别、JSON 框数量及复核状态均与预期完全一致（`PASS: daoInsertAndQuery`） | 通过 |
| TC-UT-11 | 缺陷记录 DAO（复核更新与防重） | 已存在待复核不良记录与原判合格记录 | 对不良记录调用 `DefectDao::review(Confirm)`；随后再次调用 `FalsePositive`；对合格记录调用 `Confirm` | 首次复核成功写回 `CONFIRMED`、复核人与备注；二次重复复核及与原判冲突的复核均抛出 `std::logic_error` | 首次复核状态与备注落库正确，二次复核与冲突复核均触发预期异常拦截（`PASS: daoReviewUpdateAndDuplicateGuard`） | 通过 |
| TC-UT-12 | 缺陷记录 DAO（SQL 过滤与防注入） | 已写入两条不同产线的多类别记录 | 按次要框类别 `scratch` 筛选；按产线 `line2` 筛选；左闭右开时间 `[t2-5s, t2)` 筛选；注入载荷 `"scratch' OR '1'='1"` | 次要类别命中 1 条；`line2` 命中 1 条；上限 `until=t2` 精确排除 `t2`（0 条）；注入载荷返回 0 条 | 四组多条件参数化 SQL 过滤结果分别为 `1 / 1 / 0 / 0`，无 SQL 注入风险（`PASS: daoSqlFiltersAndInjectionGuard`） | 通过 |
| TC-UT-13 | 缺陷记录 DAO（唯一约束与逻辑剔除） | 任务 `task1` 已有 `sample_no=3` 待复核记录 | 重复插入同 `(task_id, sample_no=3)`；将原记录复核为 `FALSE_POSITIVE`，分别以默认条件与 `includeFalsePositives=true` 查询 | 重复 `sample_no` 触发唯一约束异常并回滚事务；默认查询剔除误报（仅剩 1 条），开启追溯开关可见 2 条 | 唯一约束成功拒绝重复写入，逻辑剔除与误报追溯筛选条数分别为 `1` 与 `2`（`PASS: daoUniqueSampleAndLogicalExclusion`） | 通过 |

### 4.3.2 端到端集成测试用例表（`qtest_integration` / `IntegrationTestSuite`）

| 用例编号 | 测试模块 | 前置条件 | 输入数据 | 预期结果 | 实际结果 | 是否通过 |
| --- | --- | --- | --- | --- | --- | --- |
| TC-IT-01 | 模拟产线推图 → ONNX 推理 | 已准备 `inspection_sample.onnx` 与 4 张轴承样图（3 划痕 + 1 合格） | `VirtualLineSimulator` 配置 2 轮重复（8 帧），运行 `baseline` 与叠加扰动（σ=4.0、对比度 1.02、亮度 -3.0、模糊 3px）的 `disturbed` 两个工况 | 两个工况正常完成且零异常；基线处理 8 帧、丢帧 0、检出 6 帧共 6 个划痕框，输出目录生成 `summary.csv` 与 `frames.csv` | 双工况均完成，基线 `processed=8, dropped=0, positiveFrames=6, boxes=6`，两份 CSV 报告成功落盘（`PASS: pipelineSimulatorToOnnxInference`） | 通过 |
| TC-IT-02 | ONNX 推理 → 告警触发 → MySQL/SQLite 落库 | 已创建产线 `E2E-L01` 与运行中任务 `E2E-T01`（良率下限 90%、窗口 5 件、连续缺陷阈值 3 件） | 启动 `LiveInspection`（`QThread`）推送 15 帧轴承样件（前 12 帧划痕 + 后 3 帧合格），启用异步入库 | 数据库写入 15 条检测记录（12 条 `scratch` 待复核 + 3 条合格件）；自动触发 1 条连续 3 件缺陷告警（样本 3）及 11 条窗口低良率告警（样本 5–15） | 后台线程零异常完成 15 帧采集，`DefectService` 查回 15 条记录（12 不良/3 合格），`AlertService` 查回 1 条 `CONSECUTIVE_DEFECT` 与 11 条 `LOW_YIELD` 告警（`PASS: pipelineLiveInferenceAlertAndDatabase`） | 通过 |
| TC-IT-03 | 数据库统计 → Qt Charts 看板更新与复核联动 | `TC-IT-02` 已落库 15 条记录（12 不良 / 3 合格） | 实例化 `StatsPage` 加载近 7 日统计；随后对 1 条划痕记录执行 `Review::FalsePositive` 并调用 `dashboard.refresh()`，再点击 `barMode` 切换柱状图 | 初始看板显示累计 `15`、良品 `3`、不良 `12`、良率 `20.0%`，饼图与折线图正常渲染；误报剔除后看板联动更新为良品 `4`、不良 `11`、良率 `26.7%`，柱状图切换成功 | 初始与复核后 KPI 数值分别为 `15/3/12/20.0%` 与 `15/4/11/26.7%`，饼图/柱状图与近 7 日良率折线图均按预期渲染（`PASS: pipelineDashboardUpdateAndReviewFeedback`） | 通过 |

## 执行汇总

- **单元测试（`qtest_units`）**：13 项核心用例（连同 `initTestCase`/`cleanupTestCase` 共 15 项）全部通过，0 失败，耗时约 1.66 s。
- **端到端集成测试（`qtest_integration`）**：3 项流水线闭环用例（连同初始化/清理共 5 项）在本机 Windows（Qt 5.12.11 + SQLite）与 GitHub Actions 远端（Ubuntu 24.04 + MySQL 8.0 真实容器）均全部通过，0 失败。
