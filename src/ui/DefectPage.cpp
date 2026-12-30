#include "DefectPage.h"
#include "SamplePart.h"
#include "core/UserService.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDateEdit>
#include <QFile>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QItemSelectionModel>
#include <QJsonObject>
#include <QLineEdit>
#include <QPainter>
#include <QPainterPath>
#include <QSignalBlocker>
#include <QStandardItemModel>
#include <QTableView>
#include <QVBoxLayout>
#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

namespace {
QString classLabel(const QString& raw)
{
    if (raw.isEmpty()) return "合格";
    if (raw == "scratch") return "划痕";
    if (raw == "dent") return "凹坑";
    if (raw == "crack") return "裂纹";
    if (raw == "stain") return "污渍";
    if (raw == "burr") return "毛刺";
    return raw;
}

QString reviewLabel(const QString& status)
{
    if (status == "PENDING") return "待复核";
    if (status == "CONFIRMED") return "已确认缺陷";
    if (status == "FALSE_POSITIVE") return "已标记误报";
    if (status == "MISSED") return "已标记漏检";
    if (status == "NOT_REQUIRED") return "原判合格";
    return status;
}

QImage loadRecordImage(const QString& path)
{
    if (path == ":demo/scratch") {
        cv::Mat rgb;
        cv::cvtColor(samplePart(true), rgb, cv::COLOR_BGR2RGB);
        return QImage(rgb.data, rgb.cols, rgb.rows, int(rgb.step), QImage::Format_RGB888).copy();
    }
    if (path == ":demo/clean") {
        cv::Mat rgb;
        cv::cvtColor(samplePart(false), rgb, cv::COLOR_BGR2RGB);
        return QImage(rgb.data, rgb.cols, rgb.rows, int(rgb.step), QImage::Format_RGB888).copy();
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return {};
    const QByteArray bytes = file.readAll();
    cv::Mat bgr = cv::imdecode(cv::Mat(1, int(bytes.size()), CV_8U,
                               const_cast<char*>(bytes.constData())), cv::IMREAD_COLOR);
    if (bgr.empty()) return {};
    cv::Mat rgb;
    cv::cvtColor(bgr, rgb, cv::COLOR_BGR2RGB);
    return QImage(rgb.data, rgb.cols, rgb.rows, int(rgb.step), QImage::Format_RGB888).copy();
}
} // namespace

// 在未画框原图上按比例叠加数据库保存的 JSON 边界框，保证复核与原图解耦。
class RecordPreviewCanvas final : public QWidget {
public:
    void setRecord(QImage image, QJsonArray boxes, QString placeholder = {})
    {
        image_ = std::move(image);
        boxes_ = std::move(boxes);
        placeholder_ = std::move(placeholder);
        update();
    }

private:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
        QPainterPath clip;
        clip.addRoundedRect(rect(), 8, 8);
        p.setClipPath(clip);
        p.fillRect(rect(), QColor("#0d1824"));
        if (image_.isNull()) {
            p.setPen(QColor("#9eb3ce"));
            p.drawText(rect(), Qt::AlignCenter,
                       placeholder_.isEmpty() ? "点击左侧记录预览缺陷标注图" : placeholder_);
            return;
        }
        const QSize scaled = image_.size().scaled(size(), Qt::KeepAspectRatio);
        QRect area(QPoint(), scaled);
        area.moveCenter(rect().center());
        p.drawImage(area, image_);
        const double sx = double(scaled.width()) / double(image_.width());
        const double sy = double(scaled.height()) / double(image_.height());
        auto f = p.font();
        f.setBold(true);
        f.setPixelSize(13);
        p.setFont(f);
        for (const auto& entry : boxes_) {
            const auto obj = entry.toObject();
            const double x = obj.value("x").toDouble();
            const double y = obj.value("y").toDouble();
            const double w = obj.value("w").toDouble();
            const double h = obj.value("h").toDouble();
            const double score = obj.value("score").toDouble();
            const QString name = classLabel(obj.value("label").toString());
            const QRectF box(area.left() + x * sx, area.top() + y * sy, w * sx, h * sy);
            const QColor color("#f0443e");
            p.setPen(QPen(color, 2.2));
            p.drawRect(box);
            const QString text = QString("%1 %2%").arg(name).arg(score * 100.0, 0, 'f', 1);
            const int tw = p.fontMetrics().horizontalAdvance(text) + 14;
            QRect badge(qBound(0, int(box.x()), qMax(0, width() - tw)),
                        qMax(0, int(box.y()) - 24), tw, 24);
            p.fillRect(badge, color);
            p.setPen(Qt::white);
            p.drawText(badge, Qt::AlignCenter, text);
        }
    }

    QImage image_;
    QJsonArray boxes_;
    QString placeholder_;
};

DefectReviewPage::DefectReviewPage(ui::Identity identity) : id_(std::move(identity))
{
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(22, 20, 22, 20);
    root->setSpacing(16);

    // 顶部筛选栏
    auto* filterCard = ui::frame();
    auto* filterBox = new QVBoxLayout(filterCard);
    filterBox->setContentsMargins(18, 12, 18, 12);
    filterBox->setSpacing(8);
    auto* bar = new QHBoxLayout;
    bar->setSpacing(10);

    bar->addWidget(ui::label("产线", "muted"));
    line_ = new QComboBox;
    line_->setObjectName("defectLine");
    line_->setMinimumWidth(140);
    line_->addItem("全部产线", QVariant::fromValue<Id>(0));
    bar->addWidget(line_);

    bar->addWidget(ui::label("类别", "muted"));
    classBox_ = new QComboBox;
    classBox_->setObjectName("defectClass");
    classBox_->addItem("全部类别", "");
    classBox_->addItem("划痕 (scratch)", "scratch");
    classBox_->addItem("凹坑 (dent)", "dent");
    classBox_->addItem("裂纹 (crack)", "crack");
    classBox_->addItem("污渍 (stain)", "stain");
    bar->addWidget(classBox_);

    const QDate todayUtc = QDateTime::currentDateTimeUtc().date();
    bar->addWidget(ui::label("日期 (UTC)", "muted"));
    from_ = new QDateEdit(todayUtc.addDays(-6));
    from_->setObjectName("defectFrom");
    from_->setCalendarPopup(true);
    from_->setDisplayFormat("yyyy-MM-dd");
    to_ = new QDateEdit(todayUtc);
    to_->setObjectName("defectTo");
    to_->setCalendarPopup(true);
    to_->setDisplayFormat("yyyy-MM-dd");
    bar->addWidget(from_);
    bar->addWidget(ui::label("至", "muted"));
    bar->addWidget(to_);

    includeFp_ = new QCheckBox("含已剔除误报");
    includeFp_->setObjectName("defectIncludeFp");
    bar->addWidget(includeFp_);

    queryBtn_ = ui::button("查询", "defectQuery");
    queryBtn_->setProperty("primary", true);
    bar->addWidget(queryBtn_);
    bar->addStretch();
    if (!id_.session) bar->addWidget(ui::label("离线示例记录", "badge"));
    filterBox->addLayout(bar);

    error_ = ui::label("", "error");
    error_->setWordWrap(true);
    error_->hide();
    filterBox->addWidget(error_);
    root->addWidget(filterCard);

    // 主内容区：左为记录表格，右为缺陷标注图与复核操作面板
    auto* split = new QHBoxLayout;
    split->setSpacing(16);

    auto* leftCard = ui::frame();
    auto* leftBox = new QVBoxLayout(leftCard);
    leftBox->setContentsMargins(16, 14, 16, 14);
    leftBox->setSpacing(10);
    leftBox->addWidget(ui::label("检测记录列表", "section"));

    model_ = new QStandardItemModel(0, 7, this);
    model_->setHorizontalHeaderLabels({"ID", "样本号", "检测时间", "主缺陷", "置信度", "耗时(ms)", "复核状态"});
    table_ = new QTableView;
    table_->setObjectName("defectTable");
    table_->setModel(model_);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_->setAlternatingRowColors(true);
    table_->verticalHeader()->setVisible(false);
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Fixed);
    table_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Fixed);
    table_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Fixed);
    table_->setColumnWidth(0, 52);
    table_->setColumnWidth(1, 62);
    table_->setColumnWidth(2, 138);
    leftBox->addWidget(table_, 1);

    auto* pager = new QHBoxLayout;
    pageInfo_ = ui::label("共 0 条", "muted");
    pageInfo_->setObjectName("defectPageInfo");
    prevBtn_ = ui::button("上一页", "defectPrev");
    nextBtn_ = ui::button("下一页", "defectNext");
    pager->addWidget(pageInfo_);
    pager->addStretch();
    pager->addWidget(prevBtn_);
    pager->addWidget(nextBtn_);
    leftBox->addLayout(pager);
    split->addWidget(leftCard, 7);

    auto* rightCard = ui::frame();
    rightCard->setMinimumWidth(360);
    auto* rightBox = new QVBoxLayout(rightCard);
    rightBox->setContentsMargins(16, 14, 16, 14);
    rightBox->setSpacing(10);

    auto* head = new QHBoxLayout;
    head->addWidget(ui::label("缺陷标注预览与复核", "section"));
    head->addStretch();
    reviewBadge_ = ui::label("未选择", "defectReviewBadge");
    reviewBadge_->setProperty("pill", true);
    head->addWidget(reviewBadge_);
    rightBox->addLayout(head);

    preview_ = new RecordPreviewCanvas;
    preview_->setMinimumHeight(250);
    rightBox->addWidget(preview_, 1);

    meta_ = ui::label("请选择左侧检测记录查看详情", "muted");
    meta_->setObjectName("defectMeta");
    meta_->setWordWrap(true);
    rightBox->addWidget(meta_);

    noteEdit_ = new QLineEdit;
    noteEdit_->setObjectName("defectNote");
    noteEdit_->setMaxLength(500);
    noteEdit_->setPlaceholderText("输入复核备注（可选，例如：边缘反光误报）");
    rightBox->addWidget(noteEdit_);

    auto* actions = new QHBoxLayout;
    confirmBtn_ = ui::button("确认缺陷", "btnConfirm");
    confirmBtn_->setProperty("danger", true);
    fpBtn_ = ui::button("标记误报", "btnFalsePositive");
    fpBtn_->setProperty("success", true);
    missedBtn_ = ui::button("标记漏检", "btnMissed");
    actions->addWidget(confirmBtn_, 1);
    actions->addWidget(fpBtn_, 1);
    actions->addWidget(missedBtn_, 1);
    rightBox->addLayout(actions);

    split->addWidget(rightCard, 5);
    root->addLayout(split, 1);

    connect(queryBtn_, &QPushButton::clicked, this, [this] { query(1); });
    connect(prevBtn_, &QPushButton::clicked, this, [this] { if (page_ > 1) query(page_ - 1); });
    connect(nextBtn_, &QPushButton::clicked, this, [this] {
        if (qint64(page_) * PageSize < total_) query(page_ + 1);
    });
    connect(includeFp_, &QCheckBox::toggled, this, [this](bool) { query(1); });
    connect(table_->selectionModel(), &QItemSelectionModel::currentRowChanged,
            this, [this](const QModelIndex& current, const QModelIndex&) {
                showSelected(current.isValid() ? current.row() : -1);
            });
    connect(confirmBtn_, &QPushButton::clicked, this, [this] { submitReview(Review::Confirm); });
    connect(fpBtn_, &QPushButton::clicked, this, [this] { submitReview(Review::FalsePositive); });
    connect(missedBtn_, &QPushButton::clicked, this, [this] { submitReview(Review::Missed); });

    if (!id_.session) initDemoRows();
    loadLines();
    refresh();
}

void DefectReviewPage::initDemoRows()
{
    const auto now = QDateTime::currentDateTimeUtc();
    QJsonArray scratchBox;
    scratchBox.append(QJsonObject{{"label", "scratch"}, {"score", 0.941}, {"x", 834}, {"y", 224}, {"w", 72}, {"h", 104}});
    QJsonArray dentBox;
    dentBox.append(QJsonObject{{"label", "dent"}, {"score", 0.812}, {"x", 390}, {"y", 260}, {"w", 64}, {"h", 64}});

    demoRows_ = {
        DefectRecord{1003, 1, 103, 1, 0, ":demo/scratch", "scratch", "PENDING", "", now.addSecs(-120), {}, 0.052, 0.941, scratchBox},
        DefectRecord{1002, 1, 102, 1, 0, ":demo/scratch", "dent", "PENDING", "", now.addSecs(-260), {}, 0.048, 0.812, dentBox},
        DefectRecord{1001, 1, 101, 1, 0, ":demo/clean", "", "NOT_REQUIRED", "", now.addSecs(-420), {}, 0.045, 0.0, {}}
    };
}

void DefectReviewPage::loadLines()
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
            for (const auto& l : lines) line_->addItem(l.name, QVariant::fromValue<Id>(l.id));
            const int idx = line_->findData(QVariant::fromValue<Id>(selected));
            if (idx >= 0) line_->setCurrentIndex(idx);
        });
}

void DefectReviewPage::refresh() { query(1); }

void DefectReviewPage::showError(const QString& text)
{
    error_->setText(text);
    error_->setVisible(!text.isEmpty());
}

void DefectReviewPage::populateTable()
{
    model_->removeRows(0, model_->rowCount());
    for (const auto& r : rows_) {
        QList<QStandardItem*> cols;
        cols << new QStandardItem(QString::number(r.id))
             << new QStandardItem(QString::number(r.sampleNo))
             << new QStandardItem(r.detectedAt.toLocalTime().toString("MM-dd HH:mm:ss"))
             << new QStandardItem(classLabel(r.mainClass))
             << new QStandardItem(r.boxes.isEmpty() ? "—" : QString::number(r.confidence * 100.0, 'f', 1) + "%")
             << new QStandardItem(QString::number(r.inferenceMs, 'f', 2))
             << new QStandardItem(reviewLabel(r.reviewStatus));
        for (auto* c : cols) c->setTextAlignment(Qt::AlignCenter);
        model_->appendRow(cols);
    }
    const qint64 pages = qMax<qint64>(1, (total_ + PageSize - 1) / PageSize);
    pageInfo_->setText(QString("共 %1 条 · 第 %2 / %3 页").arg(total_).arg(page_).arg(pages));
    prevBtn_->setEnabled(page_ > 1);
    nextBtn_->setEnabled(qint64(page_) < pages);
    if (!rows_.isEmpty()) table_->selectRow(0);
    else showSelected(-1);
}

void DefectReviewPage::query(int pageIndex)
{
    const QDate fromDate = from_->date();
    const QDate toDate = to_->date();
    if (fromDate > toDate) {
        showError("起始日期不能晚于结束日期");
        return;
    }
    showError({});
    page_ = qMax(1, pageIndex);
    DefectFilter filter;
    filter.from = QDateTime(fromDate, QTime(0, 0, 0), Qt::UTC);
    filter.until = QDateTime(toDate.addDays(1), QTime(0, 0, 0), Qt::UTC);
    filter.lineId = line_->currentData().toULongLong();
    filter.defectClass = classBox_->currentData().toString();
    filter.includeFalsePositives = includeFp_->isChecked();

    if (!id_.session) {
        QVector<DefectRecord> filtered;
        for (const auto& r : demoRows_) {
            if (!filter.includeFalsePositives && r.reviewStatus == "FALSE_POSITIVE") continue;
            if (!filter.defectClass.isEmpty() && r.mainClass != filter.defectClass) continue;
            filtered.append(r);
        }
        rows_ = filtered;
        total_ = filtered.size();
        populateTable();
        return;
    }

    const quint64 token = ++requestId_;
    queryBtn_->setEnabled(false);
    const int p = page_;
    ui::async(this, [s = *id_.session, filter, p] {
        return DefectService().page(s, filter, p, PageSize);
    }, [this, token](const DefectPage& result, const QString& err) {
        if (token != requestId_) return;
        queryBtn_->setEnabled(true);
        if (!err.isEmpty()) { showError(err); return; }
        rows_ = result.rows;
        total_ = result.total;
        populateTable();
    });
}

void DefectReviewPage::showSelected(int row)
{
    selectedRow_ = row;
    const bool valid = row >= 0 && row < rows_.size();
    const bool canReview = !id_.session || UserService::allows(id_.user.role, Permission::Review);
    if (!valid) {
        reviewBadge_->setText("未选择");
        meta_->setText("暂无记录，请调整筛选条件或在实时检测页勾选入库后采集样本");
        preview_->setRecord({}, {});
        confirmBtn_->setEnabled(false);
        fpBtn_->setEnabled(false);
        missedBtn_->setEnabled(false);
        noteEdit_->setEnabled(false);
        return;
    }

    const auto& r = rows_[row];
    reviewBadge_->setText(reviewLabel(r.reviewStatus));
    QString detail = QString("记录 #%1  ·  样本 %2  ·  检测框 %3 个  ·  耗时 %4 ms\n时间：%5")
        .arg(r.id).arg(r.sampleNo).arg(r.boxes.size())
        .arg(r.inferenceMs, 0, 'f', 2)
        .arg(r.detectedAt.toLocalTime().toString("yyyy-MM-dd HH:mm:ss"));
    if (!r.reviewNote.isEmpty()) detail += "\n复核备注：" + r.reviewNote;
    meta_->setText(detail);
    noteEdit_->setText(r.reviewNote);

    const bool pending = r.reviewStatus == "PENDING";
    const bool notReq = r.reviewStatus == "NOT_REQUIRED";
    confirmBtn_->setEnabled(canReview && pending);
    fpBtn_->setEnabled(canReview && pending);
    missedBtn_->setEnabled(canReview && notReq);
    noteEdit_->setEnabled(canReview && (pending || notReq));

    const QString path = r.imagePath;
    const QJsonArray boxes = r.boxes;
    if (path.startsWith(":demo/")) {
        preview_->setRecord(loadRecordImage(path), boxes);
        return;
    }
    const Id expectedId = r.id;
    ui::async(this, [path] { return loadRecordImage(path); },
        [this, expectedId, boxes](const QImage& img, const QString&) {
            if (selectedRow_ < 0 || selectedRow_ >= rows_.size() || rows_[selectedRow_].id != expectedId)
                return;
            preview_->setRecord(img, boxes, img.isNull() ? "原图文件不可读取或已移除" : QString());
        });
}

void DefectReviewPage::submitReview(Review decision)
{
    if (selectedRow_ < 0 || selectedRow_ >= rows_.size()) return;
    showError({});
    const Id targetId = rows_[selectedRow_].id;
    const QString note = noteEdit_->text().trimmed();

    if (!id_.session) {
        const QString next = decision == Review::Confirm ? "CONFIRMED"
                           : decision == Review::FalsePositive ? "FALSE_POSITIVE" : "MISSED";
        for (auto& r : demoRows_) {
            if (r.id == targetId) {
                r.reviewStatus = next;
                r.reviewNote = note;
                break;
            }
        }
        query(page_);
        return;
    }

    confirmBtn_->setEnabled(false);
    fpBtn_->setEnabled(false);
    missedBtn_->setEnabled(false);
    ui::async(this, [s = *id_.session, targetId, decision, note] {
        DefectService().review(s, targetId, decision, note);
        return true;
    }, [this](bool, const QString& err) {
        if (!err.isEmpty()) {
            showError(err);
            showSelected(selectedRow_);
            return;
        }
        query(page_);
    });
}
