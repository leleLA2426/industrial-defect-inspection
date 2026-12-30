#include "TaskPage.h"
#include "core/UserService.h"
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QItemSelectionModel>
#include <QLineEdit>
#include <QSpinBox>
#include <QStandardItemModel>
#include <QTableView>
#include <QVBoxLayout>

namespace {
QString lineStatusText(const QString& s)
{
    if (s == "IDLE") return "空闲";
    if (s == "RUNNING") return "运行中";
    if (s == "MAINTENANCE") return "维护中";
    if (s == "DISABLED") return "已停用";
    return s;
}

QString taskStatusText(const QString& s)
{
    if (s == "DRAFT") return "草稿";
    if (s == "RUNNING") return "运行中";
    if (s == "PAUSED") return "已暂停";
    if (s == "FINISHED") return "已结束";
    return s;
}
} // namespace

TaskPage::TaskPage(ui::Identity identity) : id_(std::move(identity))
{
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(22, 20, 22, 20);
    root->setSpacing(14);

    // 顶部提示与刷新条
    auto* topCard = ui::frame();
    auto* topBox = new QVBoxLayout(topCard);
    topBox->setContentsMargins(18, 11, 18, 11);
    topBox->setSpacing(6);
    auto* topRow = new QHBoxLayout;
    topRow->addWidget(ui::label("产线与检测任务配置", "section"));
    topRow->addSpacing(12);
    topRow->addWidget(ui::label(canManage() ? "停用产线与结束任务替代物理删除，保留历史追溯"
                                            : "当前角色为只读视图（仅管理员或产线主管可修改）", "muted"));
    topRow->addStretch();
    if (!id_.session) topRow->addWidget(ui::label("离线示例配置", "badge"));
    refreshBtn_ = ui::button("刷新列表", "taskRefresh");
    topRow->addWidget(refreshBtn_);
    topBox->addLayout(topRow);
    error_ = ui::label("", "error");
    error_->setWordWrap(true);
    error_->hide();
    topBox->addWidget(error_);
    root->addWidget(topCard);

    // 主区域：左产线列表+表单，右任务列表+阈值参数表单
    auto* split = new QHBoxLayout;
    split->setSpacing(16);

    // 左侧：产线管理
    auto* leftCard = ui::frame();
    auto* left = new QVBoxLayout(leftCard);
    left->setContentsMargins(16, 14, 16, 14);
    left->setSpacing(10);
    left->addWidget(ui::label("产线列表", "section"));

    lineModel_ = new QStandardItemModel(0, 4, this);
    lineModel_->setHorizontalHeaderLabels({"编码", "产线名称", "位置", "状态"});
    lineTable_ = new QTableView;
    lineTable_->setObjectName("lineTable");
    lineTable_->setModel(lineModel_);
    lineTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    lineTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
    lineTable_->setSelectionMode(QAbstractItemView::SingleSelection);
    lineTable_->setAlternatingRowColors(true);
    lineTable_->verticalHeader()->setVisible(false);
    lineTable_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    left->addWidget(lineTable_, 1);

    auto* lineForm = new QFormLayout;
    lineForm->setHorizontalSpacing(10);
    lineForm->setVerticalSpacing(8);
    lineCode_ = new QLineEdit;
    lineCode_->setObjectName("lineCode");
    lineCode_->setMaxLength(40);
    lineCode_->setPlaceholderText("例如 LINE-02");
    lineName_ = new QLineEdit;
    lineName_->setObjectName("lineName");
    lineName_->setMaxLength(100);
    lineName_->setPlaceholderText("例如 二号轴承装配线");
    lineLocation_ = new QLineEdit;
    lineLocation_->setObjectName("lineLocation");
    lineLocation_->setMaxLength(160);
    lineLocation_->setPlaceholderText("例如 B车间东侧");
    lineStatus_ = new QComboBox;
    lineStatus_->setObjectName("lineStatus");
    lineStatus_->addItem("空闲 (IDLE)", "IDLE");
    lineStatus_->addItem("运行中 (RUNNING)", "RUNNING");
    lineStatus_->addItem("维护中 (MAINTENANCE)", "MAINTENANCE");
    lineStatus_->addItem("已停用 (DISABLED)", "DISABLED");
    lineForm->addRow(ui::label("产线编码", "muted"), lineCode_);
    lineForm->addRow(ui::label("产线名称", "muted"), lineName_);
    lineForm->addRow(ui::label("车间位置", "muted"), lineLocation_);
    lineForm->addRow(ui::label("运行状态", "muted"), lineStatus_);
    left->addLayout(lineForm);

    auto* lineActions = new QHBoxLayout;
    newLineBtn_ = ui::button("新建产线", "btnNewLine");
    saveLineBtn_ = ui::button("保存产线", "btnSaveLine");
    saveLineBtn_->setProperty("primary", true);
    disableLineBtn_ = ui::button("停用产线", "btnDisableLine");
    disableLineBtn_->setProperty("danger", true);
    lineActions->addWidget(newLineBtn_, 1);
    lineActions->addWidget(saveLineBtn_, 1);
    lineActions->addWidget(disableLineBtn_, 1);
    left->addLayout(lineActions);
    split->addWidget(leftCard, 5);

    // 右侧：当前产线的检测任务与阈值参数
    auto* rightCard = ui::frame();
    auto* right = new QVBoxLayout(rightCard);
    right->setContentsMargins(16, 14, 16, 14);
    right->setSpacing(10);
    right->addWidget(ui::label("检测任务与阈值参数", "section"));

    taskModel_ = new QStandardItemModel(0, 6, this);
    taskModel_->setHorizontalHeaderLabels({"编码", "任务名称", "模型文件", "置信度", "NMS", "状态"});
    taskTable_ = new QTableView;
    taskTable_->setObjectName("taskTable");
    taskTable_->setModel(taskModel_);
    taskTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    taskTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
    taskTable_->setSelectionMode(QAbstractItemView::SingleSelection);
    taskTable_->setAlternatingRowColors(true);
    taskTable_->verticalHeader()->setVisible(false);
    taskTable_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    right->addWidget(taskTable_, 1);

    auto* taskForm = new QFormLayout;
    taskForm->setHorizontalSpacing(10);
    taskForm->setVerticalSpacing(8);
    auto* codeNameRow = new QHBoxLayout;
    taskCode_ = new QLineEdit;
    taskCode_->setObjectName("taskCode");
    taskCode_->setMaxLength(64);
    taskCode_->setPlaceholderText("任务编码 (如 T-02)");
    taskName_ = new QLineEdit;
    taskName_->setObjectName("taskName");
    taskName_->setMaxLength(120);
    taskName_->setPlaceholderText("任务名称");
    codeNameRow->addWidget(taskCode_, 1);
    codeNameRow->addWidget(taskName_, 2);
    taskForm->addRow(ui::label("编码 / 名称", "muted"), codeNameRow);

    auto* modelRow = new QHBoxLayout;
    taskModelPath_ = new QLineEdit;
    taskModelPath_->setObjectName("taskModelPath");
    taskModelPath_->setMaxLength(512);
    taskModelPath_->setPlaceholderText("models/inspection_sample.onnx");
    browseModelBtn_ = ui::button("浏览…", "btnBrowseTaskModel");
    modelRow->addWidget(taskModelPath_, 1);
    modelRow->addWidget(browseModelBtn_);
    taskForm->addRow(ui::label("模型路径", "muted"), modelRow);

    auto* threshRow1 = new QHBoxLayout;
    confSpin_ = new QDoubleSpinBox;
    confSpin_->setObjectName("taskConf");
    confSpin_->setRange(0.0, 1.0);
    confSpin_->setSingleStep(0.05);
    confSpin_->setDecimals(2);
    confSpin_->setPrefix("置信度 ");
    nmsSpin_ = new QDoubleSpinBox;
    nmsSpin_->setObjectName("taskNms");
    nmsSpin_->setRange(0.0, 1.0);
    nmsSpin_->setSingleStep(0.05);
    nmsSpin_->setDecimals(2);
    nmsSpin_->setPrefix("NMS ");
    yieldSpin_ = new QDoubleSpinBox;
    yieldSpin_->setObjectName("taskMinYield");
    yieldSpin_->setRange(0.0, 1.0);
    yieldSpin_->setSingleStep(0.01);
    yieldSpin_->setDecimals(2);
    yieldSpin_->setPrefix("良率下限 ");
    threshRow1->addWidget(confSpin_, 1);
    threshRow1->addWidget(nmsSpin_, 1);
    threshRow1->addWidget(yieldSpin_, 1);
    taskForm->addRow(ui::label("检测阈值", "muted"), threshRow1);

    auto* threshRow2 = new QHBoxLayout;
    windowSpin_ = new QSpinBox;
    windowSpin_->setObjectName("taskWindow");
    windowSpin_->setRange(1, 10000);
    windowSpin_->setPrefix("良率窗口 ");
    windowSpin_->setSuffix(" 件");
    consecSpin_ = new QSpinBox;
    consecSpin_->setObjectName("taskConsec");
    consecSpin_->setRange(1, 1000);
    consecSpin_->setPrefix("连续缺陷 ");
    consecSpin_->setSuffix(" 件");
    threshRow2->addWidget(windowSpin_, 1);
    threshRow2->addWidget(consecSpin_, 1);
    taskForm->addRow(ui::label("告警窗口", "muted"), threshRow2);
    right->addLayout(taskForm);

    auto* taskActions = new QHBoxLayout;
    newTaskBtn_ = ui::button("新建任务", "btnNewTask");
    saveTaskBtn_ = ui::button("保存任务/阈值", "btnSaveTask");
    saveTaskBtn_->setProperty("primary", true);
    runTaskBtn_ = ui::button("启动", "btnTaskRun");
    runTaskBtn_->setProperty("success", true);
    pauseTaskBtn_ = ui::button("暂停", "btnTaskPause");
    finishTaskBtn_ = ui::button("结束", "btnTaskFinish");
    finishTaskBtn_->setProperty("danger", true);
    taskActions->addWidget(newTaskBtn_);
    taskActions->addWidget(saveTaskBtn_, 1);
    taskActions->addWidget(runTaskBtn_);
    taskActions->addWidget(pauseTaskBtn_);
    taskActions->addWidget(finishTaskBtn_);
    right->addLayout(taskActions);
    split->addWidget(rightCard, 7);

    root->addLayout(split, 1);

    connect(refreshBtn_, &QPushButton::clicked, this, &TaskPage::refresh);
    connect(lineTable_->selectionModel(), &QItemSelectionModel::currentRowChanged,
            this, [this](const QModelIndex& cur, const QModelIndex&) {
                selectLineRow(cur.isValid() ? cur.row() : -1);
            });
    connect(taskTable_->selectionModel(), &QItemSelectionModel::currentRowChanged,
            this, [this](const QModelIndex& cur, const QModelIndex&) {
                selectTaskRow(cur.isValid() ? cur.row() : -1);
            });
    connect(newLineBtn_, &QPushButton::clicked, this, &TaskPage::clearLineForm);
    connect(saveLineBtn_, &QPushButton::clicked, this, &TaskPage::saveLine);
    connect(disableLineBtn_, &QPushButton::clicked, this, &TaskPage::disableLine);
    connect(newTaskBtn_, &QPushButton::clicked, this, &TaskPage::clearTaskForm);
    connect(saveTaskBtn_, &QPushButton::clicked, this, &TaskPage::saveTask);
    connect(runTaskBtn_, &QPushButton::clicked, this, [this] { transitionTask("RUNNING"); });
    connect(pauseTaskBtn_, &QPushButton::clicked, this, [this] { transitionTask("PAUSED"); });
    connect(finishTaskBtn_, &QPushButton::clicked, this, [this] { transitionTask("FINISHED"); });
    connect(browseModelBtn_, &QPushButton::clicked, this, [this] {
        const QString p = QFileDialog::getOpenFileName(this, "选择 ONNX 模型", {}, "ONNX (*.onnx)");
        if (!p.isEmpty()) taskModelPath_->setText(p);
    });

    if (!id_.session) initDemoData();
    clearLineForm();
    clearTaskForm();
    refresh();
}

bool TaskPage::canManage() const
{
    return !id_.session || UserService::allows(id_.user.role, Permission::ManageTasks);
}

void TaskPage::initDemoData()
{
    demoLines_ = {
        {1, 0, "DEMO-L01", "01 轴承装配线", "A车间1号工位", "RUNNING"},
        {2, 0, "DEMO-L02", "02 端盖检测线", "A车间2号工位", "IDLE"}
    };
    demoTasks_ = {
        {101, 1, "DEMO-T01", "轴承外观缺陷检测", "models/inspection_sample.onnx", "RUNNING", {0.50, 0.45, 0.95, 100, 3}},
        {102, 2, "DEMO-T02", "端盖划痕试跑", "models/inspection_sample.onnx", "DRAFT", {0.55, 0.45, 0.96, 50, 3}}
    };
}

void TaskPage::showError(const QString& text)
{
    error_->setText(text);
    error_->setVisible(!text.isEmpty());
}

void TaskPage::refresh()
{
    showError({});
    loadLines();
}

void TaskPage::loadLines()
{
    if (!id_.session) {
        lines_ = demoLines_;
        populateLines();
        return;
    }
    const quint64 token = ++lineReq_;
    ui::async(this, [s = *id_.session] { return TaskService().lines(s); },
        [this, token](const QVector<LineConfig>& rows, const QString& err) {
            if (token != lineReq_) return;
            if (!err.isEmpty()) { showError(err); return; }
            lines_ = rows;
            populateLines();
        });
}

void TaskPage::populateLines()
{
    lineModel_->removeRows(0, lineModel_->rowCount());
    int selectIdx = 0;
    for (int i = 0; i < lines_.size(); ++i) {
        const auto& l = lines_[i];
        if (l.id == currentLineId_) selectIdx = i;
        QList<QStandardItem*> cols;
        cols << new QStandardItem(l.code)
             << new QStandardItem(l.name)
             << new QStandardItem(l.location.isEmpty() ? "—" : l.location)
             << new QStandardItem(lineStatusText(l.status));
        for (auto* c : cols) c->setTextAlignment(Qt::AlignCenter);
        lineModel_->appendRow(cols);
    }
    if (!lines_.isEmpty()) lineTable_->selectRow(selectIdx);
    else {
        currentLineId_ = 0;
        clearLineForm();
        tasks_.clear();
        populateTasks();
    }
}

void TaskPage::selectLineRow(int row)
{
    if (row < 0 || row >= lines_.size()) {
        clearLineForm();
        return;
    }
    const auto& l = lines_[row];
    currentLineId_ = l.id;
    editingLineId_ = l.id;
    lineCode_->setText(l.code);
    lineCode_->setReadOnly(true);
    lineName_->setText(l.name);
    lineLocation_->setText(l.location);
    const int idx = lineStatus_->findData(l.status);
    if (idx >= 0) lineStatus_->setCurrentIndex(idx);
    const bool editable = canManage();
    lineName_->setReadOnly(!editable);
    lineLocation_->setReadOnly(!editable);
    lineStatus_->setEnabled(editable);
    newLineBtn_->setEnabled(editable);
    saveLineBtn_->setEnabled(editable);
    disableLineBtn_->setEnabled(editable && l.status != "DISABLED");
    loadTasks(l.id);
}

void TaskPage::clearLineForm()
{
    editingLineId_ = 0;
    lineCode_->clear();
    lineCode_->setReadOnly(!canManage());
    lineName_->clear();
    lineName_->setReadOnly(!canManage());
    lineLocation_->clear();
    lineLocation_->setReadOnly(!canManage());
    lineStatus_->setCurrentIndex(0);
    lineStatus_->setEnabled(canManage());
    newLineBtn_->setEnabled(canManage());
    saveLineBtn_->setEnabled(canManage());
    disableLineBtn_->setEnabled(false);
}

void TaskPage::loadTasks(Id lineId)
{
    if (lineId == 0) {
        tasks_.clear();
        populateTasks();
        return;
    }
    if (!id_.session) {
        tasks_.clear();
        for (const auto& t : demoTasks_)
            if (t.lineId == lineId) tasks_.append(t);
        populateTasks();
        return;
    }
    const quint64 token = ++taskReq_;
    ui::async(this, [s = *id_.session, lineId] { return TaskService().tasks(s, lineId); },
        [this, token](const QVector<TaskConfig>& rows, const QString& err) {
            if (token != taskReq_) return;
            if (!err.isEmpty()) { showError(err); return; }
            tasks_ = rows;
            populateTasks();
        });
}

void TaskPage::populateTasks()
{
    taskModel_->removeRows(0, taskModel_->rowCount());
    int selectIdx = 0;
    for (int i = 0; i < tasks_.size(); ++i) {
        const auto& t = tasks_[i];
        if (t.id == editingTaskId_) selectIdx = i;
        QList<QStandardItem*> cols;
        cols << new QStandardItem(t.code)
             << new QStandardItem(t.name)
             << new QStandardItem(QFileInfo(t.modelPath).fileName())
             << new QStandardItem(QString::number(t.thresholds.confidence, 'f', 2))
             << new QStandardItem(QString::number(t.thresholds.nms, 'f', 2))
             << new QStandardItem(taskStatusText(t.status));
        for (auto* c : cols) c->setTextAlignment(Qt::AlignCenter);
        taskModel_->appendRow(cols);
    }
    if (!tasks_.isEmpty()) taskTable_->selectRow(selectIdx);
    else clearTaskForm();
}

void TaskPage::selectTaskRow(int row)
{
    if (row < 0 || row >= tasks_.size()) {
        clearTaskForm();
        return;
    }
    const auto& t = tasks_[row];
    editingTaskId_ = t.id;
    editingTaskStatus_ = t.status;
    taskCode_->setText(t.code);
    taskName_->setText(t.name);
    taskModelPath_->setText(t.modelPath);
    confSpin_->setValue(t.thresholds.confidence);
    nmsSpin_->setValue(t.thresholds.nms);
    yieldSpin_->setValue(t.thresholds.minYield);
    windowSpin_->setValue(t.thresholds.window);
    consecSpin_->setValue(t.thresholds.consecutive);

    const bool editable = canManage();
    const bool draft = t.status == "DRAFT";
    const bool finished = t.status == "FINISHED";
    taskCode_->setReadOnly(true);
    taskName_->setReadOnly(!(editable && draft));
    taskModelPath_->setReadOnly(!(editable && draft));
    browseModelBtn_->setEnabled(editable && draft);
    confSpin_->setEnabled(editable && !finished);
    nmsSpin_->setEnabled(editable && !finished);
    yieldSpin_->setEnabled(editable && !finished);
    windowSpin_->setEnabled(editable && !finished);
    consecSpin_->setEnabled(editable && !finished);
    newTaskBtn_->setEnabled(editable && currentLineId_ != 0);
    saveTaskBtn_->setEnabled(editable && !finished);
    runTaskBtn_->setEnabled(editable && (t.status == "DRAFT" || t.status == "PAUSED"));
    pauseTaskBtn_->setEnabled(editable && t.status == "RUNNING");
    finishTaskBtn_->setEnabled(editable && !finished);
}

void TaskPage::clearTaskForm()
{
    editingTaskId_ = 0;
    editingTaskStatus_ = "DRAFT";
    taskCode_->clear();
    taskName_->clear();
    taskModelPath_->setText("models/inspection_sample.onnx");
    confSpin_->setValue(0.50);
    nmsSpin_->setValue(0.45);
    yieldSpin_->setValue(0.95);
    windowSpin_->setValue(100);
    consecSpin_->setValue(3);

    const bool editable = canManage() && currentLineId_ != 0;
    taskCode_->setReadOnly(!editable);
    taskName_->setReadOnly(!editable);
    taskModelPath_->setReadOnly(!editable);
    browseModelBtn_->setEnabled(editable);
    confSpin_->setEnabled(editable);
    nmsSpin_->setEnabled(editable);
    yieldSpin_->setEnabled(editable);
    windowSpin_->setEnabled(editable);
    consecSpin_->setEnabled(editable);
    newTaskBtn_->setEnabled(editable);
    saveTaskBtn_->setEnabled(editable);
    runTaskBtn_->setEnabled(false);
    pauseTaskBtn_->setEnabled(false);
    finishTaskBtn_->setEnabled(false);
}

void TaskPage::saveLine()
{
    showError({});
    LineConfig item;
    item.id = editingLineId_;
    item.code = lineCode_->text().trimmed();
    item.name = lineName_->text().trimmed();
    item.location = lineLocation_->text().trimmed();
    item.status = lineStatus_->currentData().toString();
    if (item.code.isEmpty() || item.name.isEmpty()) {
        showError("请填写产线编码与产线名称");
        return;
    }
    if (!id_.session) {
        if (item.id == 0) {
            item.id = demoLines_.isEmpty() ? 1 : demoLines_.back().id + 1;
            demoLines_.append(item);
        } else {
            for (auto& l : demoLines_) if (l.id == item.id) { l.name = item.name; l.location = item.location; l.status = item.status; }
        }
        currentLineId_ = item.id;
        loadLines();
        return;
    }

    saveLineBtn_->setEnabled(false);
    ui::async(this, [s = *id_.session, item] {
        TaskService svc;
        if (item.id == 0) return svc.addLine(s, item);
        svc.editLine(s, item);
        return item.id;
    }, [this](Id savedId, const QString& err) {
        saveLineBtn_->setEnabled(canManage());
        if (!err.isEmpty()) { showError(err); return; }
        currentLineId_ = savedId;
        loadLines();
    });
}

void TaskPage::disableLine()
{
    if (editingLineId_ == 0) return;
    const int idx = lineStatus_->findData("DISABLED");
    if (idx >= 0) lineStatus_->setCurrentIndex(idx);
    saveLine();
}

void TaskPage::saveTask()
{
    if (currentLineId_ == 0) { showError("请先选择或创建所属产线"); return; }
    showError({});
    TaskConfig item;
    item.id = editingTaskId_;
    item.lineId = currentLineId_;
    item.code = taskCode_->text().trimmed();
    item.name = taskName_->text().trimmed();
    item.modelPath = taskModelPath_->text().trimmed();
    item.status = editingTaskStatus_;
    item.thresholds = {confSpin_->value(), nmsSpin_->value(), yieldSpin_->value(),
                       windowSpin_->value(), consecSpin_->value()};
    if (item.code.isEmpty() || item.name.isEmpty() || item.modelPath.isEmpty()) {
        showError("请填写任务编码、名称和模型路径");
        return;
    }

    if (!id_.session) {
        if (item.id == 0) {
            item.id = demoTasks_.isEmpty() ? 101 : demoTasks_.back().id + 1;
            item.status = "DRAFT";
            demoTasks_.append(item);
        } else {
            for (auto& t : demoTasks_) {
                if (t.id == item.id) {
                    if (t.status == "DRAFT") { t.name = item.name; t.modelPath = item.modelPath; }
                    t.thresholds = item.thresholds;
                }
            }
        }
        editingTaskId_ = item.id;
        loadTasks(currentLineId_);
        return;
    }

    saveTaskBtn_->setEnabled(false);
    ui::async(this, [s = *id_.session, item] {
        TaskService svc;
        if (item.id == 0) return svc.addTask(s, item);
        if (item.status == "DRAFT") svc.editDraft(s, item);
        svc.setThresholds(s, item.id, item.thresholds);
        return item.id;
    }, [this](Id savedId, const QString& err) {
        saveTaskBtn_->setEnabled(canManage());
        if (!err.isEmpty()) { showError(err); return; }
        editingTaskId_ = savedId;
        loadTasks(currentLineId_);
    });
}

void TaskPage::transitionTask(const QString& targetStatus)
{
    if (editingTaskId_ == 0) return;
    showError({});
    const Id taskId = editingTaskId_;
    const QString before = editingTaskStatus_;
    if (!id_.session) {
        for (auto& t : demoTasks_) if (t.id == taskId) t.status = targetStatus;
        loadTasks(currentLineId_);
        return;
    }
    ui::async(this, [s = *id_.session, taskId, before, targetStatus] {
        TaskService().changeStatus(s, taskId, before, targetStatus);
        return true;
    }, [this](bool, const QString& err) {
        if (!err.isEmpty()) { showError(err); return; }
        loadTasks(currentLineId_);
    });
}
