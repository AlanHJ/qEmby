#pragma once

#include <QDialog>
#include <QPoint>
#include <QString>

class ElidedLabel;
class QEvent;
class QLabel;
class QVBoxLayout;
class QWidget;


class PlayerFloatingDialog final : public QDialog
{
    Q_OBJECT
public:
    explicit PlayerFloatingDialog(QWidget *parent = nullptr);

    void setTitle(const QString &title);
    void showAutoSaveHint();
    QVBoxLayout *contentLayout() const { return m_contentLayout; }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void paintSurface();

    QWidget *m_surface = nullptr;
    QWidget *m_titleBarWidget = nullptr;
    QLabel *m_titleLabel = nullptr;
    ElidedLabel *m_titleHint = nullptr;
    QVBoxLayout *m_contentLayout = nullptr;
    bool m_isDragging = false;
    QPoint m_dragOffset;
};
