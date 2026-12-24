#pragma once

#include "moderndialogbase.h"

#include <QStringList>

class QPlainTextEdit;

class MpvInfoDialog final : public ModernDialogBase
{
    Q_OBJECT
public:
    explicit MpvInfoDialog(QWidget *parent);
    void setLines(const QStringList &lines);

protected:
    void closeEvent(QCloseEvent *event) override;

private:
    QPlainTextEdit *m_text;
};
