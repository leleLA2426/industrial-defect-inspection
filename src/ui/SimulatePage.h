#pragma once
#include "UiKit.h"
#include "simulator/VirtualLineSimulator.h"
#include <QTemporaryDir>
#include <memory>

class QComboBox;
class QDoubleSpinBox;
class QLineEdit;
class QSpinBox;
class QStandardItemModel;
class QTableView;
class DisturbanceCanvas;

// 虚拟模拟压测页。在独立工作线程运行双线程虚拟产线，主线程展示扰动预览、汇总表与 CSV 导出。
class SimulatePage final : public QWidget {
public:
    explicit SimulatePage(ui::Identity identity);
    ~SimulatePage() override;

    // 导出最近一次压测汇总 CSV（供界面按钮和自动化测试共用）。
    bool exportSummaryCsv(const QString& targetPath, QString* errorOut = nullptr) const;
    QString lastReportDirectory() const { return reportDir_; }

private:
    void updatePreview();
    void updateControls();
    void startBenchmark();
    void exportCsv();
    void showError(const QString& text);
    QString ensureBuiltinDataset();

    const ui::Identity id_;
    QString modelPath_;
    QString customDataset_;
    QString reportDir_;
    std::unique_ptr<QTemporaryDir> builtinDataset_;
    std::unique_ptr<QTemporaryDir> outputRoot_;
    VirtualLineSimulator* runner_ = nullptr;

    DisturbanceCanvas* preview_ = nullptr;
    QComboBox* datasetMode_ = nullptr;
    QComboBox* format_ = nullptr;
    QComboBox* blur_ = nullptr;
    QLineEdit* classes_ = nullptr;
    QDoubleSpinBox* noise_ = nullptr;
    QDoubleSpinBox* contrast_ = nullptr;
    QDoubleSpinBox* brightness_ = nullptr;
    QSpinBox* fps_ = nullptr;
    QSpinBox* capacity_ = nullptr;
    QSpinBox* repeats_ = nullptr;
    QPushButton* modelBtn_ = nullptr;
    QPushButton* startBtn_ = nullptr;
    QPushButton* cancelBtn_ = nullptr;
    QPushButton* exportBtn_ = nullptr;
    QLabel* status_ = nullptr;
    QLabel* error_ = nullptr;
    QLabel* kpiFps_ = nullptr;
    QLabel* kpiMean_ = nullptr;
    QLabel* kpiP95_ = nullptr;
    QLabel* kpiDrop_ = nullptr;
    QStandardItemModel* tableModel_ = nullptr;
    QTableView* table_ = nullptr;
};
