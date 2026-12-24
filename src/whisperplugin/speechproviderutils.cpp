#include "speechproviderutils.h"

#include "aisubtitleconfig.h"
#include <QCoreApplication>
#include <QVariantMap>

namespace SpeechProviderUtils {

QUrl Settings::endpoint() const
{
    switch (backend) {
    case Backend::DeepSeek:
        return QUrl(QStringLiteral("https://api.deepseek.com/v1/tools/asr"));
    case Backend::OpenAi:
        return QUrl(QStringLiteral("https://api.openai.com/v1/audio/transcriptions"));
    case Backend::Custom: {
        const QUrl url(customEndpoint.trimmed(), QUrl::StrictMode);
        if (url.isValid() && !url.host().isEmpty() && !url.authority(QUrl::FullyEncoded).contains('@') &&
            !url.hasQuery() && !url.hasFragment() &&
            (url.scheme() == QStringLiteral("https") || url.scheme() == QStringLiteral("http"))) {
            return url;
        }
        return {};
    }
    }
    return {};
}

QString backendName(Backend backend)
{
    switch (backend) {
    case Backend::DeepSeek:
        return QCoreApplication::translate("SpeechProvider", "DeepSeek");
    case Backend::OpenAi:
        return QCoreApplication::translate("SpeechProvider", "OpenAI");
    case Backend::Custom:
        return QCoreApplication::translate("SpeechProvider", "Custom (OpenAI compatible)");
    }
    return {};
}

QString iconPath(Backend backend)
{
    switch (backend) {
    case Backend::DeepSeek:
        return AiProviderUtils::iconPath(QStringLiteral("deepseek"));
    case Backend::OpenAi:
        return AiProviderUtils::iconPath(QStringLiteral("openai"));
    case Backend::Custom:
        return AiProviderUtils::iconPath(QStringLiteral("custom"));
    }
    return {};
}

bool sameOrigin(const QUrl &first, const QUrl &second)
{
    if (first.isEmpty() || second.isEmpty() || first.scheme() != second.scheme() ||
        first.host() != second.host()) return false;
    const int defaultPort = first.scheme() == QStringLiteral("https") ? 443 : 80;
    return first.port(defaultPort) == second.port(defaultPort);
}

bool canInherit(const QUrl &endpoint, const AiProviderUtils::Profile &profile)
{
    return !profile.key.isEmpty() && sameOrigin(endpoint, profile.endpoint(QStringLiteral("models")));
}

Settings load()
{
    const auto fields = AiSubtitleConfig::get<QVariantMap>(AiSubtitleConfig::AiSpeechSettings);
    Settings settings;
    if (fields.isEmpty()) {
        settings.inheritedProviderId = AiSubtitleConfig::get<QString>(AiSubtitleConfig::AiSpeechProvider);
        return settings;
    }

    const int backend = fields.value("backend").toInt();
    if (backend == static_cast<int>(Backend::OpenAi)) settings.backend = Backend::OpenAi;
    if (backend == static_cast<int>(Backend::Custom)) settings.backend = Backend::Custom;
    settings.customEndpoint = fields.value("endpoint").toString();
    settings.model = fields.value("model").toString();
    settings.inheritedProviderId = fields.value("provider").toString();
    const auto cipher = fields.value("credential").toByteArray();
    if (!cipher.isEmpty())
        settings.key = AiSubtitleConfig::storage().openSecret(cipher).value_or(QByteArray());
    return settings;
}

bool save(const Settings &settings)
{
    if (!resolve(settings).error.isEmpty()) return false;
    const auto cipher = settings.key.isEmpty() ? QByteArray()
                                               : AiSubtitleConfig::storage().sealSecret(settings.key);
    if (!settings.key.isEmpty() && cipher.isEmpty()) return false;
    AiSubtitleConfig::set(AiSubtitleConfig::AiSpeechSettings, QVariantMap{
        {"backend", static_cast<int>(settings.backend)}, {"endpoint", settings.customEndpoint},
        {"model", settings.model}, {"provider", settings.inheritedProviderId}, {"credential", cipher}
    });
    return true;
}

Connection resolve(const Settings &settings)
{
    Connection connection;
    connection.endpoint = settings.endpoint();
    if (connection.endpoint.isEmpty()) {
        connection.error = QCoreApplication::translate("SpeechProvider", "Enter a valid transcription API URL.");
        return connection;
    }
    if (settings.backend != Backend::DeepSeek) {
        connection.model = settings.model.trimmed();
        if (connection.model.isEmpty()) {
            connection.error = QCoreApplication::translate("SpeechProvider", "Enter a transcription model ID.");
            return connection;
        }
    }
    if (!settings.inheritedProviderId.isEmpty()) {
        const auto profile = AiProviderUtils::profileById(settings.inheritedProviderId);
        if (!canInherit(connection.endpoint, profile)) {
            connection.error = QCoreApplication::translate("SpeechProvider",
                "The inherited API key is unavailable for this address. Choose another key source.");
            return connection;
        }
        connection.key = profile.key;
    } else {
        connection.key = settings.key;
    }
    if (connection.key.isEmpty() && settings.backend != Backend::Custom) {
        connection.error = QCoreApplication::translate("SpeechProvider", "Configure an API key in the online speech settings.");
    }
    return connection;
}

}
