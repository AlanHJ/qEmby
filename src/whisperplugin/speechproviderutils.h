#pragma once

#include "aiproviderutils.h"

namespace SpeechProviderUtils {

enum class Backend { DeepSeek = 0, OpenAi = 1, Custom = 2 };

struct Settings {
    Backend backend = Backend::DeepSeek;
    QString customEndpoint;
    QString model;
    QString inheritedProviderId;
    QByteArray key;
    QUrl endpoint() const;
};

struct Connection {
    QUrl endpoint;
    QString model;
    QByteArray key;
    QString error;
    bool operator==(const Connection &) const = default;
};

QString backendName(Backend backend);
QString iconPath(Backend backend);
bool sameOrigin(const QUrl &first, const QUrl &second);
bool canInherit(const QUrl &endpoint, const AiProviderUtils::Profile &profile);
Settings load();
bool save(const Settings &settings);
Connection resolve(const Settings &settings);

}
