#include "UiKit.h"
#include "dao/DBManager.h"
#include <QFile>
#include <QDir>
#include <QFileInfo>
#include <QPainter>
#include <QPainterPath>
#include <stdexcept>

static void loadAssets() { Q_INIT_RESOURCE(ui_assets); }

namespace ui {
QString steelPath(const QString& relative)
{
    return QDir(QCoreApplication::applicationDirPath()).absoluteFilePath(relative);
}

bool steelAvailable()
{
    return QFileInfo(steelPath("models/neu-steel.onnx")).isFile() &&
           QFileInfo(steelPath("data/neu/images/scratches_300.jpg")).isFile();
}
void releaseConnection() { DBManager::instance().closeCurrentThread(); }

void applyStyle(QApplication& app)
{
    loadAssets();
    QFile file(":/ui/industrial.qss");
    if (!file.open(QIODevice::ReadOnly)) throw std::runtime_error("无法加载界面样式");
    app.setStyle("Fusion");
    app.setStyleSheet(QString::fromUtf8(file.readAll()));
}

QString role(const Identity& id)
{
    if (!id.session) return "访客";
    return id.user.role == Role::Admin ? "管理员" :
           id.user.role == Role::Inspector ? "质检员" : "产线主管";
}

// 控件加入布局时由 Qt 自动转移给布局所在窗口管理。
QLabel* label(QString text, const char* name)
{
    auto* l = new QLabel(text);
    l->setTextFormat(Qt::PlainText);
    l->setObjectName(name);
    return l;
}
QFrame* frame(const char* name)
{
    auto* f = new QFrame;
    f->setObjectName(name);
    return f;
}
QPushButton* button(QString text, const char* name)
{
    auto* b = new QPushButton(text);
    b->setObjectName(name);
    b->setCursor(Qt::PointingHandCursor);
    b->setAutoDefault(false);
    return b;
}

// 24 单位坐标系绘制导航图标，双倍采样保证缩放清晰。
QIcon icon(int index, QColor color)
{
    QPixmap pix(48,48);
    pix.fill(Qt::transparent);
    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing);
    p.scale(2,2);
    p.setPen(QPen(color, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    auto line = [&](int x,int y,int u,int v){ p.drawLine(x,y,u,v); };
    switch (index) {
    case 0:
        for (int i=0; i<4; ++i) {
            line(3,8,3,3); line(3,3,8,3);
            p.translate(24,0); p.rotate(90);
        }
        p.drawEllipse(QPoint(12,12),4,4); break;
    case 1:
        line(8,3,16,3); line(10,3,10,9); line(14,3,14,9);
        line(10,9,4,20); line(14,9,20,20); line(4,20,20,20); line(8,14,16,14); break;
    case 2:
        p.drawEllipse(QPoint(10,10),7,7); line(15,15,21,21);
        line(7,10,9,12); line(9,12,13,8); break;
    case 3:
        line(3,3,3,21); line(3,21,21,21);
        line(8,16,8,12); line(13,16,13,6); line(18,16,18,9); break;
    case 4:
        p.drawRoundedRect(4,4,16,17,2,2); line(8,9,16,9);
        line(8,13,16,13); line(8,17,12,17); break;
    case 5:
        for (int i=0;i<3;++i) {
            int x = i==1 ? 15 : 9, y=5+7*i;
            line(3,y,x-2,y); line(x+2,y,21,y); p.drawEllipse(QPoint(x,y),2,2);
        }
        break;
    case 6: line(6,12,10,16); line(10,16,19,7); p.drawEllipse(QPoint(12,12),10,10); break;
    case 7: line(8,8,16,16); line(8,16,16,8); p.drawEllipse(QPoint(12,12),10,10); break;
    case 8: line(3,18,10,10); line(10,10,14,14); line(14,14,21,5); line(16,5,21,5); line(21,5,21,10); break;
    }
    p.end();
    return QIcon(pix);
}
} // namespace ui
