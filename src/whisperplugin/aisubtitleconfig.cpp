#include "aisubtitleconfig.h"

#include <QCoreApplication>
#include <QDebug>
#include <QFile>
#include <QLocale>
#include <QPointer>
#include <QTranslator>
#include <atomic>

namespace {
std::atomic<const QEmbyPluginStorage::Store *> hostStorage = nullptr;
}

void AiSubtitleConfig::bind(const QEmbyPluginStorage::Store &storage)
{
    hostStorage.store(&storage);
    static QPointer<QTranslator> translator;
    if (translator) return;
    auto *catalog = new QTranslator(QCoreApplication::instance());
    translator = catalog;
    const auto applyLanguage = [catalog] {
        QCoreApplication::removeTranslator(catalog);
        const auto preference = get<QString>(QStringLiteral("general/language"), QStringLiteral("system"));
        QString locale = preference;
        if (preference.isEmpty() || preference == QStringLiteral("system")) {
            locale.clear();
            for (const auto &language : QLocale::system().uiLanguages()) {
                const auto candidate = QLocale(language).name();
                if (QFile::exists(QStringLiteral(":/i18n/qEmby_%1.qm").arg(candidate))) {
                    locale = candidate;
                    break;
                }
            }
        }
        if (locale != QStringLiteral("zh_CN") && locale != QStringLiteral("fr_FR")) return;
        if (catalog->load(QStringLiteral(":/plugins/ai-subtitles/i18n/%1.qm").arg(locale))) {
            QCoreApplication::installTranslator(catalog);
        } else {
            qWarning() << "[AI subtitles] Could not load plugin translations for" << locale;
        }
    };
    storage.observe(catalog, [applyLanguage](const QString &key) {
        if (key == QStringLiteral("general/language")) applyLanguage();
    });
    applyLanguage();
}

const QEmbyPluginStorage::Store &AiSubtitleConfig::storage()
{
    const auto *store = hostStorage.load();
    Q_ASSERT(store);
    return *store;
}
