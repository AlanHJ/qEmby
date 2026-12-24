#include "gpudevicemanager.h"

#include <config/config_keys.h>
#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>
#include <QSettings>
#include <QStandardPaths>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <iterator>
#endif

namespace {

#ifdef Q_OS_LINUX
QString readSysfsId(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QString::fromLatin1(file.readLine()).trimmed() : QString();
}
#endif

}

QList<GpuDeviceManager::Device> GpuDeviceManager::availableDevices()
{
#ifdef Q_OS_WIN
    return {
        {QStringLiteral("power-saving"), QCoreApplication::translate("PagePlayer", "Power Saving")},
        {QStringLiteral("high-performance"), QCoreApplication::translate("PagePlayer", "High Performance")}
    };
#elif defined(Q_OS_LINUX)
    const QDir drm(QStringLiteral("/sys/class/drm"));
    const QRegularExpression cardName(QStringLiteral("^card[0-9]+$"));
    const QRegularExpression pciAddress(QStringLiteral("^[0-9a-f]{4}:[0-9a-f]{2}:[0-9a-f]{2}\\.[0-7]$"));
    QList<Device> devices;
    QSet<QString> known;
    for (const auto &card : drm.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        if (!cardName.match(card).hasMatch()) continue;
        const auto path = QFileInfo(drm.filePath(card + QStringLiteral("/device"))).canonicalFilePath();
        const auto address = QFileInfo(path).fileName();
        if (!pciAddress.match(address).hasMatch() || known.contains(address)) continue;
        known.insert(address);
        auto selector = address;
        selector.replace(QLatin1Char(':'), QLatin1Char('_')).replace(QLatin1Char('.'), QLatin1Char('_'));
        const auto vendor = readSysfsId(QDir(path).filePath(QStringLiteral("vendor")));
        const auto device = readSysfsId(QDir(path).filePath(QStringLiteral("device")));
        const auto label = vendor.isEmpty() || device.isEmpty() ? address
            : QStringLiteral("%1 (%2:%3)").arg(address, vendor, device);
        devices.append({QStringLiteral("pci-") + selector, label});
    }
    return devices;
#else
    return {};
#endif
}

void GpuDeviceManager::saveWindowsPreference(const QString &id)
{
#ifdef Q_OS_WIN
    const bool automatic = id == QLatin1String("auto");
    const int preference = id == QLatin1String("power-saving") ? 1 : id == QLatin1String("high-performance") ? 2 : 0;
    if (!automatic && !preference) return;
    wchar_t executable[32768]{};
    const auto size = GetModuleFileNameW(nullptr, executable, DWORD(std::size(executable)));
    if (!size || size >= std::size(executable)) return;
    HKEY key = nullptr;
    auto status = RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\DirectX\\UserGpuPreferences", 0,
                                  nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr);
    if (status == ERROR_SUCCESS) {
        if (automatic) {
            status = RegDeleteValueW(key, executable);
            if (status == ERROR_FILE_NOT_FOUND) status = ERROR_SUCCESS;
        } else {
            const auto value = QStringLiteral("GpuPreference=%1;").arg(preference).toStdWString();
            status = RegSetValueExW(key, executable, 0, REG_SZ, reinterpret_cast<const BYTE *>(value.c_str()),
                                   DWORD((value.size() + 1) * sizeof(wchar_t)));
        }
        RegCloseKey(key);
    }
    if (status == ERROR_SUCCESS) qInfo() << "[Player GPU] Applied Windows preference" << id;
    else qWarning() << "[Player GPU] Could not set Windows preference" << "| error" << status;
#else
    Q_UNUSED(id);
#endif
}

void GpuDeviceManager::applyConfiguredPreference()
{
#if defined(Q_OS_WIN) || defined(Q_OS_LINUX)
    const auto configDir = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    const QSettings settings(QDir(configDir).filePath(QStringLiteral("config.ini")), QSettings::IniFormat);
    const auto id = settings.value(QLatin1String(ConfigKeys::PlayerGpuDevice)).toString();
    if (id.isEmpty()) return;
#if defined(Q_OS_WIN)
    saveWindowsPreference(id);
#else
    if (id == QLatin1String("auto")) return;
    const auto devices = availableDevices();
    for (const auto &device : devices) {
        if (device.id != id) continue;
        qputenv("DRI_PRIME", id.toUtf8());
        qInfo() << "[Player GPU] Applied Mesa device preference" << id;
        return;
    }
    qWarning() << "[Player GPU] Configured Mesa device is unavailable";
#endif
#endif
}
