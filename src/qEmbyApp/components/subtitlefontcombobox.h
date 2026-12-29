#pragma once

#include "moderncombobox.h"

#include <QString>

class SubtitleFontComboBox : public ModernComboBox
{
    Q_OBJECT

public:
    explicit SubtitleFontComboBox(QWidget *surface,
                                  const QString &automaticLabel,
                                  const QString &automaticValue,
                                  const QString &previewSample,
                                  QWidget *parent = nullptr);

    void selectFontFamily(const QString &family);

private:
    void ensureFamiliesPopulated();

    QString m_automaticLabel;
    QString m_automaticValue;
    bool m_familiesPopulated = false;
};
