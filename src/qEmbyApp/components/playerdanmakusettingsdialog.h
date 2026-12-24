#ifndef PLAYERDANMAKUSETTINGSDIALOG_H
#define PLAYERDANMAKUSETTINGSDIALOG_H

#include "playeroverlaydialog.h"

class QGridLayout;

class PlayerDanmakuSettingsDialog : public PlayerOverlayDialog
{
    Q_OBJECT

public:
    explicit PlayerDanmakuSettingsDialog(QWidget *parent = nullptr);

    bool requiresReload() const;

signals:
    void liveReloadRequested();

protected:
    void resizeEvent(QResizeEvent *event) override;

private:
    void scheduleLiveReload();

    bool m_requiresReload = false;
    class QTimer *m_liveReloadTimer = nullptr;
    QGridLayout *m_sliderGrid = nullptr;
    QGridLayout *m_filterGrid = nullptr;
    int m_columns = 3;
};

#endif 
