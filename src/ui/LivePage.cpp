#include "LivePage.h"
#include "SamplePart.h"
#include "core/UserService.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QMap>
#include <QPainter>
#include <QPainterPath>
#include <QSlider>
#include <QSignalBlocker>
#include <opencv2/imgproc.hpp>

namespace {
QString locate(QString path)
{
    if (QFileInfo(path).isAbsolute()) return path;
    const auto local = QDir(QCoreApplication::applicationDirPath()).filePath(path);
    return QFileInfo::exists(local) ? local : QFileInfo(path).absoluteFilePath();
}

QImage rgbImage(const cv::Mat& bgr)
{
    cv::Mat rgb;
    cv::cvtColor(bgr,rgb,cv::COLOR_BGR2RGB);
    // QImage 默认借用外部缓冲区。深拷贝后再离开工作线程，避免 Mat 释放引发花屏。
    return QImage(rgb.data,rgb.cols,rgb.rows,int(rgb.step),QImage::Format_RGB888).copy();
}

QLabel* metricLabel(QHBoxLayout* row, QString title, QString color, const char* name="value")
{
    auto* col=new QVBoxLayout;
    auto* number=ui::label("0",name);
    number->setStyleSheet("font-size:24px;font-weight:bold;color:"+color);
    col->addWidget(ui::label(title,"muted"));
    col->addWidget(number);
    row->addLayout(col,1);
    return number;
}
}

// 按同一比例缩放图像与原图坐标。标签在屏幕空间绘制，避免缩小时无法阅读。
class PreviewCanvas final : public QWidget {
public:
    void setFrame(QImage pixels,std::vector<DetectionResult> boxes)
    {
        pixels_=std::move(pixels);
        boxes_=std::move(boxes);
        update();
    }
private:
    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHints(QPainter::Antialiasing|QPainter::SmoothPixmapTransform);
        QPainterPath clip;
        clip.addRoundedRect(rect(),8,8);
        p.setClipPath(clip);
        p.fillRect(rect(),QColor("#0d1824"));
        if (pixels_.isNull()) return;
        const auto size=pixels_.size().scaled(this->size(),Qt::KeepAspectRatio);
        QRect area(QPoint(),size);
        area.moveCenter(rect().center());
        p.drawImage(area,pixels_);
        const double sx=double(size.width())/pixels_.width(), sy=double(size.height())/pixels_.height();
        auto f=p.font(); f.setBold(true); f.setPixelSize(14); p.setFont(f);
        for (const auto& d:boxes_) {
            const auto& b=d.box;
            QRectF box(area.left()+b.x*sx,area.top()+b.y*sy,b.width*sx,b.height*sy);
            const QColor color("#f0443e");
            p.setPen(QPen(color,2.5));
            p.drawRect(box);
            // 仅翻译屏幕文字。数据库保存原始模型类别，便于与 XML 标注精确匹配。
            const auto raw=QString::fromStdString(d.className);
            static const QMap<QString,QString> chinese{{"scratch","划痕"},{"scratches","划痕"},
                {"crazing","龟裂"},{"inclusion","夹杂"},{"patches","斑块"},
                {"pitted_surface","麻点"},{"rolled-in_scale","轧入氧化皮"}};
            const auto name=chinese.value(raw,raw);
            const auto text=name + "  " + QString::number(d.confidence*100,'f',1)+"%";
            const int w=p.fontMetrics().horizontalAdvance(text)+16;
            QRect badge(qBound(0,int(box.x()-1),qMax(0,width()-w)),qMax(0,int(box.y())-26),w,26);
            p.fillRect(badge,color); p.setPen(Qt::white); p.drawText(badge,Qt::AlignCenter,text);
        }
        p.setPen(QPen(QColor(195,225,250,160),2));
        for(int i=0;i<4;++i) {
            int x=i%2 ? width()-18 : 18, y=i/2 ? height()-18 : 18;
            p.drawLine(x,y,x+(i%2 ? -15 : 15),y);
            p.drawLine(x,y,x,y+(i/2 ? -15 : 15));
        }
    }
    QImage pixels_;
    std::vector<DetectionResult> boxes_;
};

LivePage::LivePage(ui::Identity identity) : id_(std::move(identity))
{
    auto* row=new QHBoxLayout(this);
    row->setContentsMargins(22,20,22,20); row->setSpacing(18);
    auto* left=new QVBoxLayout;
    left->setSpacing(16);
    row->addLayout(left,1);
    auto* view=ui::frame();
    left->addWidget(view,1);
    auto* preview=new QVBoxLayout(view);
    preview->setContentsMargins(18,15,18,18); preview->setSpacing(14);
    auto* top=new QHBoxLayout;
    top->addWidget(ui::label("检测画面","section"));
    top->addStretch();
    file_=ui::label("","muted");
    file_->setObjectName("liveFile");
    file_->setStyleSheet("font-size:13px;color:#61728b");
    top->addWidget(file_);
    status_=ui::label("待机","badge");
    top->addWidget(status_);
    preview->addLayout(top);
    image_=new PreviewCanvas;
    preview->addWidget(image_,1);
    auto* counters=ui::frame();
    left->addWidget(counters);
    auto* summary=new QHBoxLayout(counters);
    summary->setContentsMargins(22,16,16,16);
    count_=metricLabel(summary,"本次检测 / 件","#172d49","inspected");
    good_=metricLabel(summary,"合格 / 件","#008a72");
    bad_=metricLabel(summary,"不合格 / 件","#dc4240");
    yield_=metricLabel(summary,"实时良率","#1464de");
    yield_->setText("—");
    auto* right=ui::frame();
    right->setFixedWidth(322);
    row->addWidget(right);
    auto* panel=new QVBoxLayout(right);
    panel->setContentsMargins(19,16,19,17); panel->setSpacing(7);
    panel->addWidget(ui::label("检测配置","section"));
    line_=new QComboBox; task_=new QComboBox; source_=new QComboBox;
    line_->setObjectName("liveLine");
    task_->setObjectName("liveTask");
    source_->addItems({"内置轴承样件","图片文件夹…","相机 0"});
    source_->setObjectName("liveSource");
    if (ui::steelAvailable()) source_->addItem("NEU 钢材缺陷集");
    for (auto* box:{line_,task_,source_}) {
        box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        auto* field=new QHBoxLayout;
        auto* caption=ui::label(box==line_ ? "产线" : box==task_ ? "任务" : "图像源","muted");
        caption->setFixedWidth(52);
        field->addWidget(caption); field->addWidget(box,1); panel->addLayout(field);
    }
    panel->addSpacing(3);
    panel->addWidget(ui::label("ONNX 模型   ·   点击选择文件","muted"));
    model_=ui::button("载入模型");
    model_->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
    panel->addWidget(model_);
    panel->addWidget(ui::label("输出格式与类别顺序","muted"));
    auto* options=new QHBoxLayout;
    format_=new QComboBox;
    format_->addItems({"YOLOv8","v8 rows","YOLOv5"});
    classes_=new QLineEdit("scratch");
    classes_->setPlaceholderText("类别以逗号分隔");
    classes_->setToolTip("按模型类别 ID 顺序输入，例如 scratch,dent");
    options->addWidget(format_); options->addWidget(classes_,1);
    panel->addLayout(options);
    auto* threshold=new QHBoxLayout;
    threshold->addWidget(ui::label("置信度阈值","muted"));
    threshold->addStretch();
    auto* value=ui::label("50%","thresholdValue");
    value->setStyleSheet("color:#1764dc;font-weight:bold");
    threshold->addWidget(value); panel->addLayout(threshold);
    slider_=new QSlider(Qt::Horizontal);
    slider_->setObjectName("threshold");
    slider_->setRange(0,100); slider_->setValue(50); slider_->setMinimumHeight(22);
    panel->addWidget(slider_);
    connect(slider_,&QSlider::valueChanged,this,[=](int v){
        value->setText(QString::number(v)+"%");
        if(worker_) worker_->setThreshold(v);
    });
    save_=new QCheckBox("保存检测记录与图像");
    save_->setObjectName("save");
    save_->setVisible(id_.session && UserService::allows(id_.user.role,Permission::Record));
    panel->addWidget(save_);
    notice_=ui::label("NEU-DET 只有缺陷样本。未检出表示模型没有报出缺陷，不能据此推算产线良率。","badge");
    notice_->setWordWrap(true);
    notice_->hide();
    panel->addWidget(notice_);
    warning_=ui::label("","error");
    warning_->setWordWrap(true); warning_->hide();
    panel->addWidget(warning_);
    panel->addStretch();
    auto* indicators=new QHBoxLayout;
    fps_=metricLabel(indicators,"处理帧率 / FPS","#172d49");
    latency_=metricLabel(indicators,"推理耗时 / ms","#172d49");
    fps_->setText("—"); latency_->setText("—");
    panel->addLayout(indicators);
    panel->addSpacing(6);
    auto* actions=new QHBoxLayout;
    start_=ui::button("开始检测","start");
    stop_=ui::button("停止","stop");
    start_->setMinimumHeight(26); stop_->setMinimumHeight(26);
    actions->addWidget(start_,2); actions->addWidget(stop_,1); panel->addLayout(actions);
    connect(start_,&QPushButton::clicked,this,&LivePage::start);
    connect(stop_,&QPushButton::clicked,this,[this]{
        if (!worker_) return;
        worker_->requestInterruption(); stop_->setEnabled(false); status_->setText("停止中");
    });
    connect(model_,&QPushButton::clicked,this,[this]{
        auto path=QFileDialog::getOpenFileName(this,"选择检测模型",{},"ONNX (*.onnx)");
        if (!path.isEmpty()) {
            path_=path;
            if (QFileInfo(path).fileName()=="neu-steel.onnx") {
                classes_->setText(ui::steelLabels()); format_->setCurrentIndex(0);
                slider_->setValue(25);
            }
            updateControls();
        }
    });
    connect(source_,QOverload<int>::of(&QComboBox::currentIndexChanged),this,[this](int index){
        file_->clear();
        if (!id_.session) {
            line_->setItemText(0,index==3 ? "02   钢材检测线" : "01   轴承装配线");
            task_->setItemText(0,index==3 ? "热轧钢材表面检测" : "轴承外观检测");
        }
        if (index==3) {
            // 使用本地测试集时恢复训练类别顺序，防止带入轴承示例的单类标签。
            path_=ui::steelPath("models/neu-steel.onnx");
            classes_->setText(ui::steelLabels());
            classes_->setCursorPosition(0);
            classes_->setToolTip(ui::steelLabels());
            format_->setCurrentIndex(0); slider_->setValue(25);
            save_->setChecked(false);
            image_->setFrame(QImage(ui::steelPath("data/neu/images/scratches_300.jpg")),{});
        } else if (index==0) {
            selectTask(task_->currentIndex());
            image_->setFrame(rgbImage(samplePart(false)),{});
        }
        updateControls();
    });
    connect(source_,QOverload<int>::of(&QComboBox::activated),this,[this](int index){
        if(index==LiveConfig::Folder) {
            const auto path=QFileDialog::getExistingDirectory(this,"选择图片文件夹",folder_);
            if (path.isEmpty()) source_->setCurrentIndex(0);
            else { folder_=path; source_->setToolTip(path); }
        } else source_->setToolTip({});
        updateControls();
    });
    connect(task_,QOverload<int>::of(&QComboBox::currentIndexChanged),this,&LivePage::selectTask);
    connect(line_,QOverload<int>::of(&QComboBox::currentIndexChanged),this,&LivePage::loadTasks);
    updateControls();
    ui::async(this,[]{return rgbImage(samplePart(false));},[this](const QImage& img,const QString&){
        if (!worker_ && source_->currentIndex()==0 && count_->text()=="0") image_->setFrame(img,{});
    });
    if(!id_.session) line_->addItem("01   轴承装配线");
    else refresh();
}

void LivePage::refresh()
{
    if (!id_.session || worker_ || loading_) return;
    loading_=true;
    updateControls();
    const auto previous=line_->currentData();
    ui::async(this,[s=*id_.session]{return TaskService().lines(s);},
        [this,previous](const QVector<LineConfig>& lines,const QString& error){
            QSignalBlocker block(line_);
            line_->clear();
            loading_=false;
            if (!error.isEmpty() || lines.isEmpty()) {
                tasks_.clear(); task_->clear(); updateControls();
                status(error.isEmpty() ? "尚未配置产线" : error);
                return;
            }
            for (const auto& l:lines) {
                line_->addItem(l.name,l.id);
                line_->setItemData(line_->count()-1,l.status,Qt::UserRole+1);
            }
            line_->setCurrentIndex(qMax(0,line_->findData(previous)));
            loadTasks();
        });
}

LivePage::~LivePage()
{
    if (worker_) { worker_->requestInterruption(); worker_->wait(); }
}

void LivePage::status(QString text)
{
    warning_->setText(text.left(90));
    warning_->setToolTip(text);
    warning_->setVisible(!text.isEmpty());
}

void LivePage::loadTasks()
{
    const auto apply=[this](const QVector<TaskConfig>& tasks,const QString& error){
        const auto previous=task_->currentData();
        tasks_=tasks;
        QSignalBlocker guard(task_);
        task_->clear();
        for (const auto& item:tasks) task_->addItem(item.name,item.id);
        if (!tasks.isEmpty()) task_->setCurrentIndex(qMax(0,task_->findData(previous)));
        selectTask(task_->currentIndex());
        if (!error.isEmpty() || tasks.isEmpty()) status(error.isEmpty() ? "该产线没有检测任务" : error);
    };
    if (!id_.session) {
        apply({TaskConfig{0,0,"","轴承外观检测","models/inspection_sample.onnx","RUNNING",{}}},{});
        return;
    }
    loading_=true;
    updateControls();
    ui::async(this,[s=*id_.session,line=line_->currentData().toULongLong()]{
        return TaskService().tasks(s,line);
    },[=](const QVector<TaskConfig>& tasks,const QString& error){
        loading_=false;
        apply(tasks,error);
    });
}

void LivePage::selectTask(int index)
{
    const auto item=tasks_.value(index);
    path_=item.modelPath.isEmpty() ? QString() : locate(item.modelPath);
    if (source_->currentIndex()==3) {
        QSignalBlocker guard(source_);
        source_->setCurrentIndex(0);
    }
    const auto modelName=QFileInfo(path_).fileName();
    if (modelName=="neu-steel.onnx" || modelName=="inspection_sample.onnx") {
        classes_->setText(modelName=="neu-steel.onnx" ? ui::steelLabels() : "scratch");
        format_->setCurrentIndex(0);
    }
    slider_->setValue(qRound(100*item.thresholds.confidence));
    save_->setChecked(false);
    status({});
    updateControls();
}

void LivePage::updateControls()
{
    notice_->setVisible(source_->currentIndex()==3);
    const bool idle=!worker_ && !loading_;
    line_->setEnabled(idle);
    task_->setEnabled(idle);
    source_->setEnabled(idle);
    model_->setEnabled(idle);
    classes_->setEnabled(idle);
    format_->setEnabled(idle);
    const auto item=tasks_.value(task_->currentIndex());
    const bool bound=id_.session && item.status=="RUNNING" && item.id &&
        line_->currentData(Qt::UserRole+1).toString()=="RUNNING" &&
        (id_.mode=="SQLite" || (source_->currentIndex()!=3 && source_->currentIndex()!=0)) &&
        path_==locate(item.modelPath) && UserService::allows(id_.user.role,Permission::Record);
    if (!bound) save_->setChecked(false);
    save_->setEnabled(idle && bound);
    save_->setToolTip("只写入运行中的产线与绑定任务。内置样件和钢材测试集仅允许写入 SQLite。");
    model_->setText(path_.isEmpty() ? "载入模型" :
        model_->fontMetrics().elidedText(QFileInfo(path_).fileName(),Qt::ElideMiddle,248));
    model_->setToolTip(path_);
    start_->setEnabled(idle && !path_.isEmpty() && task_->currentIndex()>=0);
    stop_->setEnabled(worker_!=nullptr);
}

void LivePage::start()
{
    LiveConfig c;
    const bool steel=source_->currentIndex()==3;
    c.source=steel ? LiveConfig::Folder : LiveConfig::Source(source_->currentIndex());
    c.folder=steel ? ui::steelPath("data/neu/images") : folder_;
    c.model=path_; c.sample=samplePart;
    auto labels=classes_->text().replace("，",",").split(',',QString::SkipEmptyParts);
    for (const auto& l:labels) c.detector.classNames.push_back(l.trimmed().toStdString());
    c.detector.format=YoloFormat(format_->currentIndex());
    c.detector.intraOpNumThreads=steel ? 4 : 2;
    const auto task=tasks_.at(task_->currentIndex());
    c.detector.nmsThreshold=float(task.thresholds.nms);
    if (save_->isChecked()) { c.writer=id_.session; c.task=task.id; }
    status({});
    status_->setText("加载中");
    file_->clear();
    count_->setText("0"); good_->setText("0"); bad_->setText("0"); yield_->setText("—");
    fps_->setText("—"); latency_->setText("—");
    worker_=new LiveInspection(std::move(c),[this](LiveFrame frame){
        auto img=rgbImage(frame.bgr);
        frame.bgr.release();
        QMetaObject::invokeMethod(this,[this,img,frame=std::move(frame)]() mutable {
            image_->setFrame(img,std::move(frame.results));
            display(std::move(frame));
            if (worker_) worker_->acknowledge();
        },Qt::QueuedConnection);
    },this);
    worker_->setThreshold(slider_->value());
    connect(worker_,&QThread::finished,this,[this]{
        worker_->wait();
        const auto message=worker_->errorAfterWait();
        worker_->deleteLater(); worker_=nullptr;
        status_->setText(!message.isEmpty() ? "检测异常" :
            (stop_->isEnabled() && !file_->text().isEmpty() ? "已完成" : "已停止"));
        status(message);
        updateControls();
        if (!message.isEmpty()) {
            save_->setChecked(false);
            save_->setEnabled(false);
        }
    });
    updateControls();
    worker_->start();
}

void LivePage::display(LiveFrame frame)
{
    if (frame.totalFiles) {
        file_->setText(QString("%1    %2 / %3").arg(file_->fontMetrics().elidedText(
            frame.fileName,Qt::ElideMiddle,172)).arg(frame.count).arg(frame.totalFiles));
    }
    if (stop_->isEnabled()) status_->setText("检测中");
    count_->setText(QString::number(frame.count));
    bad_->setText(QString::number(frame.rejected));
    good_->setText(QString::number(frame.count-frame.rejected));
    yield_->setText(QString::number(100.*(frame.count-frame.rejected)/frame.count,'f',1)+"%");
    fps_->setText(frame.fps>0 ? QString::number(frame.fps,'f',1) : "—");
    latency_->setText(QString::number(frame.times.inferenceMs,'f',3));
    latency_->setToolTip(QString("预处理 %1 ms   后处理 %2 ms")
        .arg(frame.times.preprocessMs,0,'f',2).arg(frame.times.postprocessMs,0,'f',2));
}
