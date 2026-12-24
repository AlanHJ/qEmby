#include "mpvinfodialog.h"

#include <config/configstore.h>
#include <QCloseEvent>
#include <QFontDatabase>
#include <QPlainTextEdit>
#include <QScrollBar>
#include <QVBoxLayout>

namespace {
const auto geometryKey = QStringLiteral("player/mpv_info_geometry");
}

MpvInfoDialog::MpvInfoDialog(QWidget *parent)
    : ModernDialogBase(parent), m_text(new QPlainTextEdit(this))
{
    setTitle(tr("mpv Information"));
    setAttribute(Qt::WA_DeleteOnClose);
    m_text->setReadOnly(true);
    m_text->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    m_text->setLineWrapMode(QPlainTextEdit::NoWrap);
    contentLayout()->addWidget(m_text);
    resize(620, 440);
    restoreGeometry(ConfigStore::instance()->get<QByteArray>(geometryKey));
}

void MpvInfoDialog::setLines(const QStringList &lines)
{
    const auto text = lines.join(QLatin1Char('\n'));
    if (text == m_text->toPlainText()) return;
    const auto scroll = m_text->verticalScrollBar()->value();
    m_text->setPlainText(text);
    m_text->verticalScrollBar()->setValue(scroll);
}

void MpvInfoDialog::closeEvent(QCloseEvent *event)
{
    ConfigStore::instance()->set(geometryKey, saveGeometry());
    ModernDialogBase::closeEvent(event);
}
