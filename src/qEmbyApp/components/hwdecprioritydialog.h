#ifndef HWDECPRIORITYDIALOG_H
#define HWDECPRIORITYDIALOG_H

#include "moderndialogbase.h"
#include <QStringList>

class ModernSwitch;
class QListWidget;

class HwdecPriorityDialog : public ModernDialogBase {
    Q_OBJECT
public:
    explicit HwdecPriorityDialog(QWidget *parent = nullptr);

    QString priorityChain() const;
    bool hwdecEnabled() const;

private:
    void populateDecoders(QStringList priority);
    void restoreDefaults();
    static QStringList availableDecoders();

    ModernSwitch *m_enableCheck = nullptr;
    QListWidget *m_list = nullptr;
};

#endif
