#ifndef YALN_SPLIT_HANDLE_H
#define YALN_SPLIT_HANDLE_H

#include <QWidget>

// 分屏对比的竖线手柄：一条覆盖全高的窄条（宽 16px），只在竖线附近接收鼠标，
// 因此不会干扰 Vulkan 渲染区的相机旋转/平移/缩放。
// 拖动时发出 splitMoved(ratio)，ratio ∈ [0.02, 0.98]，主窗口据此更新 scissor 分屏位置。
class YalnSplitHandle : public QWidget
{
    Q_OBJECT

public:
    explicit YalnSplitHandle(QWidget* parent = nullptr);

    void setRatio(float ratio);
    float ratio() const { return m_ratio; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    // 把鼠标全局位置换算成相对宿主的归一化比例
    float ratioFromGlobal(const QPoint& globalPos) const;

    float m_ratio = 0.5f;
};

#endif // YALN_SPLIT_HANDLE_H
