#pragma once
#include "model/BusinessTypes.h"
#include <QApplication>
#include <QFrame>
#include <QFutureWatcher>
#include <QLabel>
#include <QPushButton>
#include <QtConcurrent/QtConcurrentRun>
#include <optional>

namespace ui {
// 以下顺序取自固定版本 ONNX 的 names 元数据，不能按中文标签排序。
inline QString steelLabels() { return "crazing,inclusion,patches,pitted_surface,rolled-in_scale,scratches"; }
bool steelAvailable();
QString steelPath(const QString& relative);
// 未持有会话时仅使用独立演示数据，不能调用受保护业务。
struct Identity {
    std::optional<Session> session;
    UserInfo user;
    QString mode = "离线演示";
};
void applyStyle(QApplication&);
QString role(const Identity&);
QLabel* label(QString text, const char* name = "");
QFrame* frame(const char* name = "card");
QPushButton* button(QString text, const char* name = "");
QIcon icon(int index, QColor color = Qt::white);
void releaseConnection();

// 只向工作线程传递值类型。监视器归页面所有，页面关闭后自动断开回调。
template<class T> struct Reply { T data{}; QString error; };
template<class Work, class Done> void async(QWidget* page, Work work, Done done)
{
    using Result = Reply<decltype(work())>;
    auto* watcher = new QFutureWatcher<Result>(page);
    QObject::connect(watcher, &QFutureWatcher<Result>::finished, page, [watcher, done] {
        watcher->deleteLater();
        const auto result = watcher->result();
        done(result.data, result.error);
    });
    watcher->setFuture(QtConcurrent::run([work] {
        Result result;
        try { result.data = work(); }
        catch (const std::exception& e) { result.error = QString::fromUtf8(e.what()); }
        catch (...) { result.error = "后台任务失败"; }
        releaseConnection();
        return result;
    }));
}
} // namespace ui
