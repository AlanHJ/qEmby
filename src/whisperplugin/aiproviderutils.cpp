#include "aiproviderutils.h"

#include "aisubtitleconfig.h"
#include <QCoreApplication>
#include <QLocale>
#include <QHostAddress>
#include <QStringList>
#include <algorithm>

namespace AiProviderUtils {
QString iconPath(const QString &type)
{
    static const QStringList brandedTypes{
        QStringLiteral("deepseek"), QStringLiteral("openai"), QStringLiteral("qwen"),
        QStringLiteral("gemini"), QStringLiteral("claude"), QStringLiteral("ollama")
    };
    return brandedTypes.contains(type) ? QStringLiteral(":/svg/dark/ai-%1.svg").arg(type)
                                       : QStringLiteral(":/svg/dark/server.svg");
}

QUrl Profile::endpoint(const QString &resource) const
{
    QUrl url(baseUrl.trimmed(), QUrl::StrictMode);
    if (!url.isValid() || url.host().isEmpty() || !url.userInfo().isEmpty() ||
        url.hasQuery() || url.hasFragment() ||
        (url.scheme() != "https" && url.scheme() != "http")) return {};
    if (isLocalTranslation() && url.host() != QStringLiteral("localhost") &&
        !QHostAddress(url.host()).isLoopback()) return {};
    QString path = url.path();
    while (path.endsWith('/')) path.chop(1);
    const QString chat = QStringLiteral("/chat/completions");
    if (path.endsWith(chat)) path.chop(chat.size());
    url.setPath(path + '/' + resource);
    return url;
}

QString Profile::connectionError() const
{
    if (isLocalTranslation() && endpoint("models").isEmpty())
        return QCoreApplication::translate("AiProvider", "Enter a local llama-server URL, for example http://127.0.0.1:8080/v1.");
    if (endpoint("models").isEmpty())
        return QCoreApplication::translate("AiProvider", "Enter a valid API base URL.");
    if (key.isEmpty() && !isLocalTranslation() && type != "custom" && type != "ollama")
        return QCoreApplication::translate("AiProvider", "Enter the provider's API key under Settings → Plugins → AI subtitles.");
    return {};
}

QString Profile::validationError() const
{
    const QString error = connectionError();
    if (!error.isEmpty()) return error;
    if (name.trimmed().isEmpty() || model.trimmed().isEmpty())
        return QCoreApplication::translate("AiProvider", "Enter a provider name and model ID.");
    return {};
}

QList<Profile> presets()
{
    return {
        {{}, "openai", QCoreApplication::translate("AiProvider", "OpenAI"), "https://api.openai.com/v1", "gpt-5.4-nano", {}},
        {{}, "deepseek", QCoreApplication::translate("AiProvider", "DeepSeek"), "https://api.deepseek.com", "deepseek-flash", {}},
        {{}, "qwen", QCoreApplication::translate("AiProvider", "Qwen (Alibaba Cloud)"), "https://dashscope.aliyuncs.com/compatible-mode/v1", "qwen-flash", {}},
        {{}, "gemini", QCoreApplication::translate("AiProvider", "Google Gemini"), "https://generativelanguage.googleapis.com/v1beta/openai", "gemini-flash-latest", {}},
        {{}, "claude", QCoreApplication::translate("AiProvider", "Anthropic"), "https://api.anthropic.com/v1", "claude-haiku-5-5", {}},
        {{}, "ollama", QCoreApplication::translate("AiProvider", "Ollama"), "http://localhost:11434/v1", "qwen3:8b", {}},
        {{}, "local-hymt", QCoreApplication::translate("AiProvider", "Local offline translation (Hy-MT)"), "http://127.0.0.1:8080/v1", {}, {}},
        {{}, "custom", QCoreApplication::translate("AiProvider", "Custom (OpenAI compatible)"), {}, {}, {}}
    };
}

namespace {
Profile restoreProfile(const QString &id, const QVariantMap &fields)
{
    
    const QString legacyType = id.startsWith("custom-") ? QStringLiteral("custom") : id;
    Profile p{id, fields.value("type", legacyType).toString(), fields.value("name").toString(),
              fields.value("url").toString(), fields.value("model").toString(), {}};
    const auto cipher = fields.value("credential").toByteArray();
    if (!cipher.isEmpty())
        p.key = AiSubtitleConfig::storage().openSecret(cipher).value_or(QByteArray());
    return p;
}
}

QList<Profile> profiles()
{
    QList<Profile> result;
    const auto saved = AiSubtitleConfig::get<QVariantMap>(AiSubtitleConfig::AiProfiles);
    for (auto it = saved.cbegin(); it != saved.cend(); ++it)
        result.append(restoreProfile(it.key(), it.value().toMap()));
    std::stable_sort(result.begin(), result.end(), [](const Profile &left, const Profile &right) {
        return QString::localeAwareCompare(left.name, right.name) < 0;
    });
    return result;
}

QString activeId()
{
    return AiSubtitleConfig::get<QString>(AiSubtitleConfig::AiProvider);
}

Profile profileById(const QString &id)
{
    const auto saved = AiSubtitleConfig::get<QVariantMap>(AiSubtitleConfig::AiProfiles);
    return id.isEmpty() || !saved.contains(id) ? Profile{} : restoreProfile(id, saved.value(id).toMap());
}

Profile activeProfile()
{
    return profileById(activeId());
}

bool save(const Profile &profile)
{
    if (profile.id.isEmpty() || !profile.validationError().isEmpty()) return false;
    auto saved = AiSubtitleConfig::get<QVariantMap>(AiSubtitleConfig::AiProfiles);
    const auto cipher = profile.key.isEmpty() ? QByteArray() : AiSubtitleConfig::storage().sealSecret(profile.key);
    if (!profile.key.isEmpty() && cipher.isEmpty()) return false;
    saved.insert(profile.id, QVariantMap{{"type", profile.type}, {"name", profile.name}, {"url", profile.baseUrl},
                                         {"model", profile.model}, {"credential", cipher}});
    AiSubtitleConfig::set(AiSubtitleConfig::AiProfiles, saved);
    return true;
}

void remove(const QString &id)
{
    if (activeId() == id) setActive({});
    if (AiSubtitleConfig::get<QString>(AiSubtitleConfig::AiSpeechProvider) == id)
        AiSubtitleConfig::set(AiSubtitleConfig::AiSpeechProvider, QString());
    auto saved = AiSubtitleConfig::get<QVariantMap>(AiSubtitleConfig::AiProfiles);
    if (saved.remove(id)) AiSubtitleConfig::set(AiSubtitleConfig::AiProfiles, saved);
}

void setActive(const QString &id)
{
    if (id.isEmpty() || AiSubtitleConfig::get<QVariantMap>(AiSubtitleConfig::AiProfiles).contains(id))
        AiSubtitleConfig::set(AiSubtitleConfig::AiProvider, id);
}

QString targetLanguage()
{
    const auto lang = AiSubtitleConfig::get<QString>(AiSubtitleConfig::AiLanguage);
    return lang.isEmpty() ? QLocale().bcp47Name() : lang;
}
}
