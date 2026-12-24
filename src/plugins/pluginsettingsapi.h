#pragma once

#include <cstdint>
#include "pluginstorageapi.h"

class QComboBox;
class QAbstractButton;
class QDialog;
class QHBoxLayout;
class QIcon;
class QLabel;
class QObject;
class QPushButton;
class QSlider;
class QString;
class QVariant;
class QVBoxLayout;
class QWidget;

namespace QEmbyPluginSettings {

inline constexpr char InterfaceId[] = "org.qemby.plugin-settings";
inline constexpr std::uint32_t InterfaceVersion = 5;



struct Ui {
    QWidget *(*createCard)(QWidget *parent, const QString &icon, const QString &title, const QString &description,
                           QWidget *control, const QString &configKey, const QVariant &fallback);
    QWidget *(*createRow)(QWidget *parent, const QString &icon, QHBoxLayout **layout);
    void (*expandRow)(QWidget *row);
    void (*setRowIcon)(QWidget *row, const QString &icon);
    QComboBox *(*createComboBox)(QWidget *parent);
    void (*setComboItemIcon)(QComboBox *combo, int index, const QString &icon);
    void (*setComboPopupSurface)(QComboBox *combo, QWidget *surface);
    void (*setComboMaxTextWidth)(QComboBox *combo, int width);
    QAbstractButton *(*createSwitch)(QWidget *parent);
    QLabel *(*createLabel)(QWidget *parent, bool title);
    void (*setLabelText)(QLabel *label, const QString &text);
    QPushButton *(*createButton)(QWidget *parent, const QString &text);
    QDialog *(*createDialog)(QWidget *parent, const QString &title, QVBoxLayout **content);
    QIcon (*icon)(const QString &path);
    void (*onThemeChanged)(QObject *context, void (*refresh)(void *), void *data);
    bool (*confirmDeletion)(QWidget *parent, const QString &title, const QString &message,
                            const QString &accept, const QString &cancel);
    void (*showMessage)(const QString &message, int durationMs);
    QSlider *(*createSlider)(QWidget *parent);
    QComboBox *(*createPlayerFontCombo)(QWidget *surface, const QString &automaticLabel, const QString &previewText);
    const QEmbyPluginStorage::Store &storage;
    QAbstractButton *(*createPlayerSettingReset)(const QString &settingName, QWidget *parent);
};

struct Provider {
    
    QWidget *(*create)(QWidget *parent, const Ui &ui, const QString &configDirectory);
};

}
