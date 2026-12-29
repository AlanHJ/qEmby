#include "mpvinfodialog.h"

MpvInfoDialog::MpvInfoDialog(QWidget *parent)
    : PlayerInfoDialog(tr("mpv Information"), parent, QSize(620, 540))
{
    setEmptyMessage(tr("Collecting playback information..."));
    setCopyToolTip(tr("Copy all mpv information"));
}
