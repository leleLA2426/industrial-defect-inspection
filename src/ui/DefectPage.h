#pragma once
#include "UiKit.h"
#include "core/DefectService.h"
#include "core/ModuleServices.h"

class QCheckBox;
class QComboBox;
class QDateEdit;
class QLineEdit;
class QStandardItemModel;
class QTableView;
class RecordPreviewCanvas;

// 缺陷追溯与复核页。使用 QTableView 分页展示记录，右侧预览缺陷标注图并执行人工复核。
// 类名避开 model/BusinessTypes.h 中的分页结构体 DefectPage。
class DefectReviewPage final : public QWidget {
public:
    explicit DefectReviewPage(ui::Identity identity);
    void refresh();

private:
    void loadLines();
    void populateTable();
    void query(int pageIndex);
    void showSelected(int row);
    void submitReview(Review decision);
    void showError(const QString& text);
    void initDemoRows();

    const ui::Identity id_;
    QVector<DefectRecord> rows_;
    QVector<DefectRecord> demoRows_;
    qint64 total_ = 0;
    int page_ = 1;
    static constexpr int PageSize = 20;
    quint64 requestId_ = 0;
    int selectedRow_ = -1;

    QComboBox* line_ = nullptr;
    QComboBox* classBox_ = nullptr;
    QDateEdit* from_ = nullptr;
    QDateEdit* to_ = nullptr;
    QCheckBox* includeFp_ = nullptr;
    QPushButton* queryBtn_ = nullptr;
    QPushButton* prevBtn_ = nullptr;
    QPushButton* nextBtn_ = nullptr;
    QPushButton* confirmBtn_ = nullptr;
    QPushButton* fpBtn_ = nullptr;
    QPushButton* missedBtn_ = nullptr;
    QLineEdit* noteEdit_ = nullptr;
    QLabel* pageInfo_ = nullptr;
    QLabel* reviewBadge_ = nullptr;
    QLabel* meta_ = nullptr;
    QLabel* error_ = nullptr;
    QStandardItemModel* model_ = nullptr;
    QTableView* table_ = nullptr;
    RecordPreviewCanvas* preview_ = nullptr;
};
