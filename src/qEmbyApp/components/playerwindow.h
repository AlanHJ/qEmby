#ifndef PLAYERWINDOW_H
#define PLAYERWINDOW_H

#include <QWidget>
#include <QVariant>
#include <QPointer>

class QEmbyCore;
class PlayerView;
namespace QWK {
class WidgetWindowAgent;
}




class PlayerWindow : public QWidget
{
    Q_OBJECT
public:
    explicit PlayerWindow(QEmbyCore* core, QWidget *parent = nullptr);
    ~PlayerWindow() override;

    void playMedia(const QString &mediaId, const QString &title,
                   const QString &streamUrl, long long startPositionTicks = 0,
                   const QVariant& sourceInfoVar = QVariant());

#ifdef Q_OS_WIN
protected:
    bool nativeEvent(const QByteArray &type, void *message, qintptr *result) override;
#endif

private:
    void setMacSystemButtonsVisible(bool visible);

    PlayerView* m_playerView = nullptr;
    QWK::WidgetWindowAgent* m_windowAgent = nullptr;
};

#endif 
