#pragma once
#include "UiKit.h"
#include "core/ModuleServices.h"

class QComboBox;
class QDoubleSpinBox;
class QLineEdit;
class QSpinBox;
class QStandardItemModel;
class QTableView;

// 产线与任务管理页。支持产线与检测任务的新建、编辑、阈值调整与状态流转（停用/结束替代物理删除）。
class TaskPage final : public QWidget {
public:
    explicit TaskPage(ui::Identity identity);
    void refresh();

private:
    void initDemoData();
    void loadLines();
    void loadTasks(Id lineId);
    void populateLines();
    void populateTasks();
    void selectLineRow(int row);
    void selectTaskRow(int row);
    void clearLineForm();
    void clearTaskForm();
    void saveLine();
    void disableLine();
    void saveTask();
    void transitionTask(const QString& targetStatus);
    void showError(const QString& text);
    bool canManage() const;

    const ui::Identity id_;
    QVector<LineConfig> lines_;
    QVector<TaskConfig> tasks_;
    QVector<LineConfig> demoLines_;
    QVector<TaskConfig> demoTasks_;
    Id currentLineId_ = 0;
    Id editingLineId_ = 0;
    Id editingTaskId_ = 0;
    QString editingTaskStatus_;
    quint64 lineReq_ = 0;
    quint64 taskReq_ = 0;

    QStandardItemModel* lineModel_ = nullptr;
    QTableView* lineTable_ = nullptr;
    QLineEdit* lineCode_ = nullptr;
    QLineEdit* lineName_ = nullptr;
    QLineEdit* lineLocation_ = nullptr;
    QComboBox* lineStatus_ = nullptr;
    QPushButton* newLineBtn_ = nullptr;
    QPushButton* saveLineBtn_ = nullptr;
    QPushButton* disableLineBtn_ = nullptr;

    QStandardItemModel* taskModel_ = nullptr;
    QTableView* taskTable_ = nullptr;
    QLineEdit* taskCode_ = nullptr;
    QLineEdit* taskName_ = nullptr;
    QLineEdit* taskModelPath_ = nullptr;
    QPushButton* browseModelBtn_ = nullptr;
    QDoubleSpinBox* confSpin_ = nullptr;
    QDoubleSpinBox* nmsSpin_ = nullptr;
    QDoubleSpinBox* yieldSpin_ = nullptr;
    QSpinBox* windowSpin_ = nullptr;
    QSpinBox* consecSpin_ = nullptr;
    QPushButton* newTaskBtn_ = nullptr;
    QPushButton* saveTaskBtn_ = nullptr;
    QPushButton* runTaskBtn_ = nullptr;
    QPushButton* pauseTaskBtn_ = nullptr;
    QPushButton* finishTaskBtn_ = nullptr;
    QPushButton* refreshBtn_ = nullptr;
    QLabel* error_ = nullptr;
};
