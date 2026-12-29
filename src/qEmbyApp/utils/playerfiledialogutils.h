#pragma once

#include "windowutils.h"

#include <QFileDialog>
#include <QPointer>


namespace PlayerFileDialogUtils {

enum class Action { Open, OpenMultiple, Save };

inline QStringList selectFiles(QWidget *parent, Action action, const QString &title,
                               const QString &initialPath, const QString &filter)
{


    if (WindowUtils::playerContext(parent) != WindowUtils::PlayerContext::Playback) {
        if (action == Action::OpenMultiple)
            return QFileDialog::getOpenFileNames(parent, title, initialPath, filter);
        const auto path = action == Action::Save
            ? QFileDialog::getSaveFileName(parent, title, initialPath, filter)
            : QFileDialog::getOpenFileName(parent, title, initialPath, filter);
        return path.isEmpty() ? QStringList{} : QStringList{path};
    }

    QPointer<QFileDialog> dialog = new QFileDialog(parent);
    dialog->setOption(QFileDialog::DontUseNativeDialog);
    dialog->setObjectName(QStringLiteral("playerFileDialog"));
#ifdef Q_OS_LINUX
    dialog->setOption(QFileDialog::DontUseCustomDirectoryIcons);
#endif
    dialog->setWindowTitle(title);
    dialog->setNameFilter(filter);
    if (action == Action::Save) {
        dialog->setFileMode(QFileDialog::AnyFile);
        dialog->setAcceptMode(QFileDialog::AcceptSave);
        dialog->selectFile(initialPath);
    } else {
        dialog->setFileMode(action == Action::OpenMultiple ? QFileDialog::ExistingFiles
                                                          : QFileDialog::ExistingFile);
        if (!initialPath.isEmpty()) dialog->setDirectory(initialPath);
    }

    const int result = dialog->exec();
    if (!dialog) return {};
    const auto paths = result == QDialog::Accepted ? dialog->selectedFiles() : QStringList{};
    dialog->deleteLater();
    return paths;
}

}
