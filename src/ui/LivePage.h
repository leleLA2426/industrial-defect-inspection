#pragma once
#include "UiKit.h"
#include "core/LiveInspection.h"
#include "core/ModuleServices.h"

class QComboBox;
class QLineEdit;
class QSlider;
class QCheckBox;
class PreviewCanvas;

// 主线程只管理控件和显示状态。页面销毁前停止采集，防止线程回调悬空。
class LivePage final : public QWidget {
public:
    explicit LivePage(ui::Identity identity);
    ~LivePage() override;
    void refresh();
private:
    bool loading_ = false;
    void loadTasks();
    void selectTask(int index);
    void updateControls();
    void start();
    void display(LiveFrame frame);
    void status(QString text);
    const ui::Identity id_;
    QVector<TaskConfig> tasks_;
    QString path_, folder_;
    LiveInspection* worker_ = nullptr;
    PreviewCanvas* image_;
    QComboBox *line_, *task_, *source_, *format_;
    QLineEdit* classes_;
    QPushButton *model_, *start_, *stop_;
    QCheckBox* save_;
    QSlider* slider_;
    QLabel *status_, *warning_, *fps_, *latency_, *count_, *good_, *bad_, *yield_;
    QLabel *file_, *notice_;
};
