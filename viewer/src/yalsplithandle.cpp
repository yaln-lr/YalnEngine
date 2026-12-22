#include "../include/yalsplithandle.h"

#include <QPainter>

namespace {
constexpr int kHandleWidth = 16;
constexpr float kMinRatio = 0.02f;
constexpr float kMaxRatio = 0.98f;
}

YalnSplitHandle::YalnSplitHandle(QWidget* parent)
    : QWidget(parent)
{
    setFixedWidth(kHandleWidth);
    setCursor(Qt::SplitHCursor);
    setAttribute(Qt::WA_TranslucentBackground, true);
    setAttribute(Qt::WA_NoSystemBackground, true);
    // 拖动由 QtViewer 处理（原生 QWindow 事件优先级更高），手柄仅作视觉提示，鼠标穿透
    setAttribute(Qt::WA_TransparentForMouseEvents, true);
    setMouseTracking(false);
}

void YalnSplitHandle::setRatio(float ratio)
{
    m_ratio = qBound(kMinRatio, ratio, kMaxRatio);
    updateGeometry();
}

void YalnSplitHandle::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);

    const int mid = width() / 2;

    // 竖线本体：高对比描边，暗背景/亮背景都可见
    painter.setPen(QPen(QColor(0, 0, 0, 220), 4));
    painter.drawLine(mid, 0, mid, height());
    painter.setPen(QPen(QColor(120, 230, 255, 255), 2));
    painter.drawLine(mid, 0, mid, height());

    // 中央水滴把手，提示可拖动
    const int gripY = height() / 2;
    painter.setBrush(QColor(30, 30, 30, 230));
    painter.setPen(QPen(QColor(120, 230, 255, 255), 2));
    painter.drawRoundedRect(QRect(mid - 6, gripY - 14, 12, 28), 5, 5);
    painter.setPen(QColor(200, 240, 255));
    painter.drawLine(mid - 3, gripY - 6, mid + 3, gripY - 6);
    painter.drawLine(mid - 3, gripY,     mid + 3, gripY);
    painter.drawLine(mid - 3, gripY + 6, mid + 3, gripY + 6);
}

