#ifndef ASSSUBTITLEOVERRIDECOMBOBOX_H
#define ASSSUBTITLEOVERRIDECOMBOBOX_H

#include "moderncombobox.h"

class AssSubtitleOverrideComboBox : public ModernComboBox
{
    Q_OBJECT

public:
    explicit AssSubtitleOverrideComboBox(QWidget *parent = nullptr);

private:
    void selectStoredMode(const QString &mode);
};

#endif 
