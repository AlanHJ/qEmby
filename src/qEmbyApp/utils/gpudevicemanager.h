#pragma once

#include <QList>
#include <QString>

namespace GpuDeviceManager {

struct Device {
    QString id;
    QString label;
};

QList<Device> availableDevices();
void saveWindowsPreference(const QString &id);
void applyConfiguredPreference();

}
