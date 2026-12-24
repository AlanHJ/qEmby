#pragma once

#include <QProcess>
#include <QNetworkAccessManager>
#include <QTimer>
#include <QDir>
#include <QDeadlineTimer>
#include <QLockFile>
#include <memory>

class LocalTranslationService : public QObject
{
    Q_OBJECT
public:
    static LocalTranslationService &instance();
    static constexpr char ProfileId[] = "qemby-managed-hymt";
    static constexpr char VulkanDirectory[] = "llama-b8100-vulkan";
    static constexpr char CudaDirectory[] = "llama-b8100-cuda";
    static constexpr char RuntimeKey[] = "ai/ui/llama_executable";
    static constexpr char ModelKey[] = "ai/ui/translation_gguf";
    static constexpr char ModelDirectoryKey[] = "ai/ui/translation_model_directory";
    QDir directory() const;
    QDir modelDirectory() const;
    QString executable() const;
    QString model() const;
    bool running() const;
    bool ready() const { return m_ready; }
    QString status() const { return m_status; }
    void start(bool activate);
    void stop();
signals:
    void changed();
private:
    explicit LocalTranslationService(QObject *parent);
    void probe();
    void setStatus(const QString &message);
    std::unique_ptr<QLockFile> m_useLock;
    QProcess m_process;
    QNetworkAccessManager m_network;
    QTimer m_probeTimer;
    QString m_status;
    bool m_retryOnCpu = false;
    bool m_ready = false;
    QString m_activationServer;
    bool m_activate = false;
    bool m_stopping = false;
    bool m_timedOut = false;
    QDeadlineTimer m_loadDeadline;
    quint64 m_generation = 0;
};
