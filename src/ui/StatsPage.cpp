#include "StatsPage.h"
#include <QButtonGroup>
#include <QComboBox>
#include <QDateEdit>
#include <QHBoxLayout>
#include <QPainter>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <QtCharts/QBarCategoryAxis>
#include <QtCharts/QBarSeries>
#include <QtCharts/QBarSet>
#include <QtCharts/QChart>
#include <QtCharts/QChartView>
#include <QtCharts/QLineSeries>
#include <QtCharts/QPieSeries>
#include <QtCharts/QPieSlice>
#include <QtCharts/QValueAxis>
#include <algorithm>
#include <cmath>

QT_CHARTS_USE_NAMESPACE

namespace {
QString displayCategory(const QString& label)
{
    if (label == "scratch") return "划痕";
    if (label == "dent") return "凹坑";
    if (label == "crack") return "裂纹";
    if (label == "stain") return "污渍";
    if (label == "burr") return "毛刺";
    return label;
}

const QVector<QColor>& paletteColors()
{
    static const QVector<QColor> colors{
        QColor("#1d68eb"), QColor("#0ea5a4"), QColor("#f59e0b"),
        QColor("#e5484d"), QColor("#6366f1"), QColor("#64748b")
    };
    return colors;
}

QFrame* kpiCard(const QString& title, const QString& color, int iconIndex,
                const char* valueName, QLabel*& outValue)
{
    auto* card = ui::frame();
    auto* box = new QVBoxLayout(card);
    box->setContentsMargins(20, 16, 20, 16);
    box->setSpacing(8);
    auto* head = new QHBoxLayout;
    head->addWidget(ui::label(title, "muted"));
    head->addStretch();
    auto* badge = ui::label("");
    badge->setPixmap(ui::icon(iconIndex, QColor(color)).pixmap(22, 22));
    head->addWidget(badge);
    box->addLayout(head);
    outValue = ui::label("—", valueName);
    outValue->setStyleSheet("font-size:26px;font-weight:bold;color:" + color);
    box->addWidget(outValue);
    return card;
}

QChart* baseChart()
{
    auto* chart = new QChart;
    chart->setBackgroundVisible(false);
    chart->setMargins(QMargins(6, 6, 6, 6));
    chart->setAnimationOptions(QChart::NoAnimation);
    return chart;
}

// 离线演示专用固定示例数据，不访问数据库，避免与生产记录混淆。
Dashboard demoDashboard(const QDate& fromDate, const QDate& toDate, Id lineId)
{
    Dashboard data;
    const bool singleLine = lineId != 0;
    const double scale = singleLine ? 0.55 : 1.0;
    const QVector<double> rates{0.946, 0.958, 0.932, 0.964, 0.971, 0.952, 0.968};
    const QVector<qint64> volumes{168, 182, 174, 190, 176, 164, 186};
    const int span = qBound(1, int(fromDate.daysTo(toDate)) + 1, 14);
    for (int i = 0; i < span; ++i) {
        const QDate day = fromDate.addDays(i);
        const qint64 total = qMax<qint64>(1, qRound64(volumes[i % volumes.size()] * scale));
        const double rate = rates[i % rates.size()];
        const qint64 good = qBound<qint64>(0, qRound64(total * rate), total);
        data.total += total;
        data.good += good;
        data.days.append({day, total, good, double(good) / double(total)});
    }
    const QVector<QPair<QString, qint64>> raw{
        {"scratch", qMax<qint64>(1, qRound64(34 * scale))},
        {"dent", qMax<qint64>(1, qRound64(21 * scale))},
        {"crack", qMax<qint64>(1, qRound64(13 * scale))},
        {"stain", qMax<qint64>(1, qRound64(8 * scale))}
    };
    qint64 boxes = 0;
    for (const auto& item : raw) boxes += item.second;
    for (const auto& item : raw) {
        data.categories.append({item.first, item.second,
                                boxes > 0 ? double(item.second) / double(boxes) : 0.0});
    }
    return data;
}
} // namespace

StatsPage::StatsPage(ui::Identity identity) : id_(std::move(identity))
{
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(22, 20, 22, 20);
    root->setSpacing(16);

    // 筛选工具栏：产线选择、UTC 日期区间与快捷刷新。
    auto* filterCard = ui::frame();
    auto* filterBox = new QVBoxLayout(filterCard);
    filterBox->setContentsMargins(18, 12, 18, 12);
    filterBox->setSpacing(8);
    auto* bar = new QHBoxLayout;
    bar->setSpacing(10);
    bar->addWidget(ui::label("产线", "muted"));
    line_ = new QComboBox;
    line_->setObjectName("statsLine");
    line_->setMinimumWidth(160);
    line_->addItem("全部产线", QVariant::fromValue<Id>(0));
    bar->addWidget(line_);
    bar->addSpacing(6);

    const QDate todayUtc = QDateTime::currentDateTimeUtc().date();
    bar->addWidget(ui::label("统计日期 (UTC)", "muted"));
    from_ = new QDateEdit(todayUtc.addDays(-6));
    from_->setObjectName("statsFrom");
    from_->setCalendarPopup(true);
    from_->setDisplayFormat("yyyy-MM-dd");
    to_ = new QDateEdit(todayUtc);
    to_->setObjectName("statsTo");
    to_->setCalendarPopup(true);
    to_->setDisplayFormat("yyyy-MM-dd");
    bar->addWidget(from_);
    bar->addWidget(ui::label("至", "muted"));
    bar->addWidget(to_);

    auto* recentBtn = ui::button("近 7 日", "recentDays");
    refreshBtn_ = ui::button("刷新", "statsRefresh");
    bar->addWidget(recentBtn);
    bar->addWidget(refreshBtn_);
    bar->addStretch();
    bar->addWidget(ui::label(id_.session ? "复核口径 · UTC 日历" : "离线示例数据",
                             id_.session ? "muted" : "badge"));
    filterBox->addLayout(bar);

    error_ = ui::label("", "error");
    error_->setWordWrap(true);
    error_->hide();
    filterBox->addWidget(error_);
    root->addWidget(filterCard);

    // 关键指标卡片：总数、复核后良品、有效不良、区间良率。
    auto* kpis = new QHBoxLayout;
    kpis->setSpacing(16);
    kpis->addWidget(kpiCard("累计检测 / 件", "#172d49", 3, "statsTotal", total_), 1);
    kpis->addWidget(kpiCard("复核后良品 / 件", "#008a72", 6, "statsGood", good_), 1);
    kpis->addWidget(kpiCard("有效不良 / 件", "#dc4240", 7, "statsBad", bad_), 1);
    kpis->addWidget(kpiCard("区间良率", "#1464de", 8, "statsYield", yield_), 1);
    root->addLayout(kpis);

    // 双图表区：左为各类型缺陷分布（饼图/柱状图切换），右为近 7 日产线良率折线图。
    auto* charts = new QHBoxLayout;
    charts->setSpacing(16);

    auto* catCard = ui::frame();
    auto* catLayout = new QVBoxLayout(catCard);
    catLayout->setContentsMargins(18, 16, 18, 14);
    catLayout->setSpacing(10);
    auto* catHead = new QHBoxLayout;
    catHead->addWidget(ui::label("各类型缺陷分布", "section"));
    catHead->addStretch();
    pieBtn_ = ui::button("饼图", "pieMode");
    barBtn_ = ui::button("柱状图", "barMode");
    pieBtn_->setCheckable(true);
    barBtn_->setCheckable(true);
    pieBtn_->setChecked(true);
    auto* modeGroup = new QButtonGroup(this);
    modeGroup->setExclusive(true);
    modeGroup->addButton(pieBtn_, 0);
    modeGroup->addButton(barBtn_, 1);
    catHead->addWidget(pieBtn_);
    catHead->addWidget(barBtn_);
    catLayout->addLayout(catHead);

    categoryView_ = new QChartView(baseChart());
    categoryView_->setObjectName("categoryChart");
    categoryView_->setRenderHint(QPainter::Antialiasing);
    categoryView_->setFrameShape(QFrame::NoFrame);
    categoryView_->setBackgroundBrush(Qt::white);
    categoryView_->setStyleSheet("background: white; border: none;");
    categoryView_->setMinimumHeight(300);
    catLayout->addWidget(categoryView_, 1);
    charts->addWidget(catCard, 5);

    auto* trendCard = ui::frame();
    auto* trendLayout = new QVBoxLayout(trendCard);
    trendLayout->setContentsMargins(18, 16, 18, 14);
    trendLayout->setSpacing(10);
    auto* trendHead = new QHBoxLayout;
    trendTitle_ = ui::label("近 7 日产线良率趋势", "section");
    trendHead->addWidget(trendTitle_);
    trendHead->addStretch();
    trendHead->addWidget(ui::label("按件统计 · 单位 %", "muted"));
    trendLayout->addLayout(trendHead);

    trendView_ = new QChartView(baseChart());
    trendView_->setObjectName("trendChart");
    trendView_->setRenderHint(QPainter::Antialiasing);
    trendView_->setFrameShape(QFrame::NoFrame);
    trendView_->setBackgroundBrush(Qt::white);
    trendView_->setStyleSheet("background: white; border: none;");
    trendView_->setMinimumHeight(300);
    trendLayout->addWidget(trendView_, 1);
    charts->addWidget(trendCard, 6);

    root->addLayout(charts, 1);

    connect(modeGroup, QOverload<int>::of(&QButtonGroup::buttonClicked), this, [this](int mode) {
        barMode_ = (mode == 1);
        renderCategories();
    });
    connect(refreshBtn_, &QPushButton::clicked, this, &StatsPage::refresh);
    connect(recentBtn, &QPushButton::clicked, this, [this] {
        const QDate today = QDateTime::currentDateTimeUtc().date();
        {
            QSignalBlocker b1(from_);
            QSignalBlocker b2(to_);
            from_->setDate(today.addDays(-6));
            to_->setDate(today);
        }
        refresh();
    });
    connect(line_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) { refresh(); });
    connect(from_, &QDateEdit::dateChanged, this, [this](const QDate&) { refresh(); });
    connect(to_, &QDateEdit::dateChanged, this, [this](const QDate&) { refresh(); });

    loadLines();
    refresh();
}

void StatsPage::loadLines()
{
    if (!id_.session) {
        QSignalBlocker guard(line_);
        line_->addItem("01   轴承装配线", QVariant::fromValue<Id>(1));
        return;
    }
    ui::async(this, [s = *id_.session] { return TaskService().lines(s); },
        [this](const QVector<LineConfig>& lines, const QString& error) {
            if (!error.isEmpty()) { showError(error); return; }
            const Id selected = line_->currentData().toULongLong();
            QSignalBlocker guard(line_);
            line_->clear();
            line_->addItem("全部产线", QVariant::fromValue<Id>(0));
            for (const auto& l : lines)
                line_->addItem(l.name, QVariant::fromValue<Id>(l.id));
            const int idx = line_->findData(QVariant::fromValue<Id>(selected));
            if (idx >= 0) line_->setCurrentIndex(idx);
        });
}

void StatsPage::refresh()
{
    const QDate fromDate = from_->date();
    const QDate toDate = to_->date();
    if (fromDate > toDate) {
        showError("起始日期不能晚于结束日期");
        return;
    }
    showError({});
    const qint64 daysSpan = fromDate.daysTo(toDate) + 1;
    trendTitle_->setText(daysSpan == 7 ? "近 7 日产线良率趋势"
                                       : QString("产线良率趋势（%1 天）").arg(daysSpan));
    const Id lineId = line_->currentData().toULongLong();
    if (!id_.session) {
        apply(demoDashboard(fromDate, toDate, lineId));
        return;
    }
    const quint64 token = ++requestId_;
    const QDateTime fromUtc(fromDate, QTime(0, 0, 0), Qt::UTC);
    const QDateTime untilUtc(toDate.addDays(1), QTime(0, 0, 0), Qt::UTC);
    refreshBtn_->setEnabled(false);
    ui::async(this, [s = *id_.session, fromUtc, untilUtc, lineId] {
        return StatsService().summary(s, fromUtc, untilUtc, lineId);
    }, [this, token](const Dashboard& result, const QString& error) {
        if (token != requestId_) return;
        refreshBtn_->setEnabled(true);
        if (!error.isEmpty()) { showError(error); return; }
        apply(result);
    });
}

void StatsPage::showError(const QString& text)
{
    error_->setText(text);
    error_->setVisible(!text.isEmpty());
}

void StatsPage::apply(const Dashboard& summary)
{
    data_ = summary;
    const qint64 bad = qMax<qint64>(0, data_.total - data_.good);
    total_->setText(QString::number(data_.total));
    good_->setText(QString::number(data_.good));
    bad_->setText(QString::number(bad));
    yield_->setText(data_.total > 0
        ? QString::number(100.0 * double(data_.good) / double(data_.total), 'f', 1) + "%"
        : "—");
    renderCategories();
    renderTrend();
}

void StatsPage::renderCategories()
{
    // QChartView::setChart 接管新图表所有权，旧图表需显式释放，避免反复刷新泄漏内存。
    auto* chart = baseChart();
    const auto& colors = paletteColors();

    if (data_.categories.isEmpty()) {
        chart->setTitle("所选区间暂无有效缺陷记录");
        chart->setTitleBrush(QBrush(QColor("#63758d")));
        chart->legend()->hide();
    } else if (!barMode_) {
        auto* series = new QPieSeries;
        series->setHoleSize(0.42);
        series->setPieSize(0.72);
        for (int i = 0; i < data_.categories.size(); ++i) {
            const auto& item = data_.categories[i];
            const QString caption = QString("%1  %2 (%3%)")
                .arg(displayCategory(item.label))
                .arg(item.boxes)
                .arg(item.fraction * 100.0, 0, 'f', 1);
            auto* slice = series->append(caption, double(item.boxes));
            slice->setColor(colors[i % colors.size()]);
            slice->setBorderColor(Qt::white);
            slice->setBorderWidth(2);
            slice->setLabelVisible(false);
        }
        chart->addSeries(series);
        chart->legend()->setVisible(true);
        chart->legend()->setAlignment(Qt::AlignRight);
        chart->legend()->setMarkerShape(QLegend::MarkerShapeCircle);
        chart->legend()->setLabelColor(QColor("#182d46"));
    } else {
        auto* set = new QBarSet("缺陷框数");
        set->setColor(QColor("#1d68eb"));
        set->setBorderColor(QColor("#1d68eb"));
        set->setLabelColor(QColor("#182d46"));
        QStringList labels;
        qint64 maxBoxes = 0;
        for (const auto& item : data_.categories) {
            *set << double(item.boxes);
            labels << displayCategory(item.label);
            maxBoxes = qMax(maxBoxes, item.boxes);
        }
        auto* series = new QBarSeries;
        series->setBarWidth(0.52);
        series->setLabelsVisible(true);
        series->setLabelsPosition(QAbstractBarSeries::LabelsOutsideEnd);
        series->append(set);
        chart->addSeries(series);
        chart->legend()->hide();

        auto* axisX = new QBarCategoryAxis;
        axisX->append(labels);
        axisX->setLabelsColor(QColor("#475b75"));
        axisX->setGridLineVisible(false);
        chart->addAxis(axisX, Qt::AlignBottom);
        series->attachAxis(axisX);

        auto* axisY = new QValueAxis;
        const double rawStep = qMax(1.0, double(maxBoxes) / 4.0);
        const double mag = std::pow(10.0, std::floor(std::log10(rawStep)));
        const double norm = rawStep / mag;
        const int step = int((norm <= 1.0 ? 1.0 : norm <= 2.0 ? 2.0 : norm <= 5.0 ? 5.0 : 10.0) * mag);
        const int upper = qMax(4, step * 5);
        axisY->setRange(0, upper);
        axisY->setTickCount(6);
        axisY->setLabelFormat("%d");
        axisY->setLabelsColor(QColor("#475b75"));
        axisY->setGridLineColor(QColor("#e7edf5"));
        chart->addAxis(axisY, Qt::AlignLeft);
        series->attachAxis(axisY);
    }

    auto* previous = categoryView_->chart();
    categoryView_->setChart(chart);
    delete previous;
}

void StatsPage::renderTrend()
{
    auto* chart = baseChart();
    const QDate fromDate = from_->date();
    const QDate toDate = to_->date();
    const qint64 span = fromDate.daysTo(toDate) + 1;

    // 区间不超过 14 天时展开完整日历轴；更长区间按实际有数据的日期展示，避免横轴拥挤。
    QVector<QDate> axisDates;
    if (span <= 14) {
        for (qint64 i = 0; i < span; ++i) axisDates.append(fromDate.addDays(i));
    } else {
        for (const auto& d : data_.days) axisDates.append(d.dayUtc);
        if (axisDates.isEmpty()) axisDates << fromDate << toDate;
    }

    QStringList dateLabels;
    for (const auto& d : axisDates) dateLabels << d.toString("MM-dd");

    auto* yieldLine = new QLineSeries;
    yieldLine->setName("日良率");
    yieldLine->setPen(QPen(QColor("#1d68eb"), 2.6));
    yieldLine->setPointsVisible(true);
    yieldLine->setPointLabelsVisible(axisDates.size() <= 10);
    yieldLine->setPointLabelsFormat("@yPoint%");
    yieldLine->setPointLabelsColor(QColor("#182d46"));
    yieldLine->setPointLabelsClipping(false);

    double minPct = 100.0;
    for (const auto& d : data_.days) {
        const int idx = axisDates.indexOf(d.dayUtc);
        if (idx >= 0) {
            const double pct = std::round(d.fraction * 1000.0) / 10.0;
            yieldLine->append(idx, pct);
            minPct = qMin(minPct, pct);
        }
    }

    auto* targetLine = new QLineSeries;
    targetLine->setName("目标线 95%");
    targetLine->setPen(QPen(QColor("#0ea5a4"), 1.6, Qt::DashLine));
    const int lastIdx = qMax(0, axisDates.size() - 1);
    targetLine->append(0, 95.0);
    if (lastIdx > 0) targetLine->append(lastIdx, 95.0);

    chart->addSeries(targetLine);
    chart->addSeries(yieldLine);

    if (data_.days.isEmpty()) {
        chart->setTitle("所选区间暂无检测汇总记录");
        chart->setTitleBrush(QBrush(QColor("#63758d")));
    }

    auto* axisX = new QBarCategoryAxis;
    axisX->append(dateLabels);
    axisX->setLabelsColor(QColor("#475b75"));
    axisX->setGridLineVisible(false);
    chart->addAxis(axisX, Qt::AlignBottom);
    targetLine->attachAxis(axisX);
    yieldLine->attachAxis(axisX);

    // 良率均高于 75% 时自动收窄纵轴下限以突出波动，否则固定展示 0%–100%。
    const double lowerY = (!data_.days.isEmpty() && minPct >= 75.0)
        ? qMax(0.0, std::floor((minPct - 5.0) / 10.0) * 10.0)
        : 0.0;
    auto* axisY = new QValueAxis;
    axisY->setRange(lowerY, 100.0);
    axisY->setTickCount(lowerY >= 80.0 ? 5 : 6);
    axisY->setLabelFormat("%.0f%%");
    axisY->setLabelsColor(QColor("#475b75"));
    axisY->setGridLineColor(QColor("#e7edf5"));
    chart->addAxis(axisY, Qt::AlignLeft);
    targetLine->attachAxis(axisY);
    yieldLine->attachAxis(axisY);

    chart->legend()->setVisible(true);
    chart->legend()->setAlignment(Qt::AlignBottom);
    chart->legend()->setLabelColor(QColor("#182d46"));

    auto* previous = trendView_->chart();
    trendView_->setChart(chart);
    delete previous;
}
