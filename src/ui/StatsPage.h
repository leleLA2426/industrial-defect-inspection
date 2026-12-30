#pragma once
#include "UiKit.h"
#include "core/ModuleServices.h"

class QComboBox;
class QDateEdit;

namespace QtCharts {
class QChartView;
}

// 良率统计看板页。未持有会话时展示独立演示数据，正式会话经 StatsService 后台异步查询。
class StatsPage final : public QWidget {
public:
    explicit StatsPage(ui::Identity identity);
    void refresh();

private:
    void loadLines();
    void apply(const Dashboard& summary);
    void renderCategories();
    void renderTrend();
    void showError(const QString& text);

    const ui::Identity id_;
    Dashboard data_;
    bool barMode_ = false;
    quint64 requestId_ = 0;

    QComboBox* line_ = nullptr;
    QDateEdit* from_ = nullptr;
    QDateEdit* to_ = nullptr;
    QPushButton* pieBtn_ = nullptr;
    QPushButton* barBtn_ = nullptr;
    QPushButton* refreshBtn_ = nullptr;
    QLabel* total_ = nullptr;
    QLabel* good_ = nullptr;
    QLabel* bad_ = nullptr;
    QLabel* yield_ = nullptr;
    QLabel* trendTitle_ = nullptr;
    QLabel* error_ = nullptr;
    QtCharts::QChartView* categoryView_ = nullptr;
    QtCharts::QChartView* trendView_ = nullptr;
};
