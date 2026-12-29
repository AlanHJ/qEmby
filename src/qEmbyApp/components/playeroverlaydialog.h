#ifndef PLAYEROVERLAYDIALOG_H
#define PLAYEROVERLAYDIALOG_H

#include <QPoint>
#include <QSize>
#include <QWidget>

class QLabel;
class ElidedLabel;
class QEvent;
class QMouseEvent;
class QShowEvent;
class QResizeEvent;
class QToolButton;
class QHBoxLayout;
class QVBoxLayout;
class QWidget;

class PlayerOverlayDialog : public QWidget
{
    Q_OBJECT

public:
    enum DialogCode
    {
        Rejected = 0,
        Accepted = 1
    };

    explicit PlayerOverlayDialog(QWidget *parent = nullptr, bool scrollContent = false);

    void setTitle(const QString &title);
    void setSurfaceObjectName(const QString &name);
    void setSurfacePreferredSize(const QSize &size);
    QWidget *surfaceWidget() const;
    QVBoxLayout *contentLayout() const { return m_contentLayout; }
    void addTitleBarWidget(QWidget *widget);
    void showAutoSaveHint();
    static QToolButton *createSettingResetButton(const QString &settingName, QWidget *parent);

signals:
    void finished(int result);
    void accepted();
    void rejected();

public slots:
    void open();
    void accept();
    void reject();

protected:
    void setSurfacePreferredWidth(int width);
    void setCenteredTitleHint(const QString &text);
    void showEvent(QShowEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;


private:
    void updateCenteredTitleHint();
    void syncOverlayGeometry();
    void updateSurfaceBounds();
    bool isInsideSurface(const QPoint &pos) const;

    QWidget *m_surface = nullptr;
    QWidget *m_titleBarWidget = nullptr;
    QHBoxLayout *m_titleBarLayout = nullptr;
    QLabel *m_titleLabel = nullptr;
    ElidedLabel *m_titleHint = nullptr;
    bool m_centeredTitleHint = false;
    QVBoxLayout *m_contentLayout = nullptr;
    QSize m_surfacePreferredSize;
    bool m_resultEmitted = false;

    
    bool m_isDragging = false;
    QPoint m_dragStartGlobalPos;
    QPoint m_surfaceDragStartPos;
    QPoint m_surfaceOffset;
};

#endif 
