#include "officialruntime.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QMutex>
#include <QMutexLocker>
#include <QProcess>
#include <QTemporaryDir>
#include <qt_windows.h>

namespace OfficialWhisper {
namespace {

struct Release {
    Package package;
    const char *directory;
    const char *sha256;
};

constexpr Release cpu{{"b5907", "whisper-bin-x64.zip", 9168428, "2026-11-20T15:48:53Z"},
    "whisper-b5907-win-x64", "ecca07b277d943e9b9f4712856a144b857271a6b333104e511e1988e80db582b"};
constexpr Release cuda{{"b5907", "whisper-bin-win-cuda-12.4.0-x64.zip", 735571214, "2026-11-20T15:48:53Z"},
    "whisper-b5907-win-cuda-12.4-x64", "34f872ce724ca1ff0a4afca481853e5ee74250f8cb22153e499f953562846039"};

const Release &release(Backend backend)
{
    return backend == Backend::Cuda ? cuda : cpu;
}

template <typename Function>
Function resolve(HMODULE module, const char *name)
{
    return module ? reinterpret_cast<Function>(GetProcAddress(module, name)) : nullptr;
}

HMODULE openLibrary(const QDir &directory, const QString &name)
{
    const auto path = QDir::toNativeSeparators(directory.absoluteFilePath(name)).toStdWString();
    return LoadLibraryExW(path.c_str(), nullptr,
        LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
}

}

Backend recommended()
{
    static const auto backend = [] {
        const auto driver = LoadLibraryExW(L"nvcuda.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        const auto init = resolve<int (WINAPI *)(unsigned int)>(driver, "cuInit");
        const auto version = resolve<int (WINAPI *)(int *)>(driver, "cuDriverGetVersion");
        const auto devices = resolve<int (WINAPI *)(int *)>(driver, "cuDeviceGetCount");
        const auto getDevice = resolve<int (WINAPI *)(int *, int)>(driver, "cuDeviceGet");
        const auto capability = resolve<int (WINAPI *)(int *, int *, int)>(driver, "cuDeviceComputeCapability");
        int driverVersion = 0;
        int count = 0;
        int firstDevice = 0;
        int major = 0;
        int minor = 0;
        const bool supported = init && version && devices && getDevice && capability &&
            version(&driverVersion) == 0 && driverVersion >= 12040 && init(0) == 0 &&
            devices(&count) == 0 && count > 0 && getDevice(&firstDevice, 0) == 0 &&
            capability(&major, &minor, firstDevice) == 0 && major >= 5;
        if (driver) FreeLibrary(driver);
        return supported ? Backend::Cuda : Backend::Cpu;
    }();
    return backend;
}

namespace {

bool hasRuntime(const QDir &directory, Backend backend)
{
    const QStringList required{QStringLiteral("whisper.dll"), QStringLiteral("ggml.dll"),
        QStringLiteral("ggml-base.dll"), QStringLiteral("ggml-cpu-x64.dll")};
    for (const auto &name : required) {
        if (!QFileInfo(directory.filePath(name)).isFile()) return false;
    }
    return backend == Backend::Cpu || QFileInfo(directory.filePath(QStringLiteral("ggml-cuda.dll"))).isFile();
}

QDir runtimeDirectory(const char *root, Backend backend)
{
    return QDir(QDir(QString::fromUtf8(root)).filePath(QString::fromLatin1(release(backend).directory)));
}

}

bool installed(Backend backend, const char *root)
{
    return hasRuntime(runtimeDirectory(root, backend), backend);
}

std::int64_t installedSize(Backend backend, const char *root)
{
    const auto directory = runtimeDirectory(root, backend);
    if (!directory.exists()) return -1;
    QDirIterator files(directory.absolutePath(), QDir::Files | QDir::Hidden | QDir::System | QDir::NoSymLinks,
                       QDirIterator::Subdirectories);
    std::int64_t size = 0;
    while (files.hasNext()) {
        files.next();
        size += files.fileInfo().size();
    }
    return size;
}

namespace {

HANDLE openUsageFile(const QDir &root, Backend backend, DWORD sharing)
{
    const auto name = QString::fromLatin1(release(backend).directory) + QStringLiteral(".use");
    const auto path = QDir::toNativeSeparators(root.absoluteFilePath(name)).toStdWString();
    return CreateFileW(path.c_str(), GENERIC_READ, sharing, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
}

}

RemoveResult removeRuntime(Backend backend, const char *runtimeRoot)
{
    const QDir root(QString::fromUtf8(runtimeRoot));
    QLockFile lock(root.filePath(QStringLiteral(".install.lock")));
    lock.setStaleLockTime(0);
    if (!lock.tryLock()) return RemoveResult::Failed;

    auto directory = runtimeDirectory(runtimeRoot, backend);
    if (!directory.exists()) return RemoveResult::Removed;
    const auto usage = openUsageFile(root, backend, 0);
    if (usage == INVALID_HANDLE_VALUE)
        return GetLastError() == ERROR_SHARING_VIOLATION ? RemoveResult::InUse : RemoveResult::Failed;
    CloseHandle(usage);

    const auto canonicalRoot = root.canonicalPath();
    const auto directoryPath = QDir::toNativeSeparators(directory.absolutePath()).toStdWString();
    const auto directoryAttributes = GetFileAttributesW(directoryPath.c_str());
    if (directoryAttributes == INVALID_FILE_ATTRIBUTES || (directoryAttributes & FILE_ATTRIBUTE_REPARSE_POINT) ||
        canonicalRoot.isEmpty() || directory.canonicalPath().compare(
            QDir(canonicalRoot).filePath(QString::fromLatin1(release(backend).directory)), Qt::CaseInsensitive) != 0)
        return RemoveResult::Failed;
    {
        QDirIterator entries(directory.absolutePath(), QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System,
                             QDirIterator::Subdirectories);
        while (entries.hasNext()) {
            const auto path = QDir::toNativeSeparators(entries.next()).toStdWString();
            const auto attributes = GetFileAttributesW(path.c_str());
            if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT))
                return RemoveResult::Failed;
        }
    }
    const bool removed = directory.removeRecursively();
    qInfo() << "[Whisper runtime] Remove" << release(backend).package.archive << "| success" << removed;
    return removed ? RemoveResult::Removed : RemoveResult::Failed;
}

namespace {

bool runCommand(const QString &program, const QStringList &args, const QString &directory)
{
    QProcess process;
    process.setWorkingDirectory(directory);
    process.setStandardOutputFile(QProcess::nullDevice());
    process.setStandardErrorFile(QProcess::nullDevice());
    process.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *args) {
        args->flags |= CREATE_NO_WINDOW;
    });
    process.start(program, args);
    if (!process.waitForStarted(5000)) return false;
    if (process.state() != QProcess::NotRunning && !process.waitForFinished(120000)) {
        process.kill();
        process.waitForFinished(3000);
        return false;
    }
    return process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0;
}

}

bool install(Backend backend, const char *runtimeRoot, const char *archivePath)
{
    const auto &selected = release(backend);
    QFile archive(QString::fromUtf8(archivePath));
    if (!archive.open(QIODevice::ReadOnly) || archive.size() != selected.package.size) {
        qWarning() << "[Whisper runtime] Invalid archive size or path" << selected.package.archive;
        return false;
    }

    QDir root(QString::fromUtf8(runtimeRoot));
    if (!QDir().mkpath(root.absolutePath())) return false;
    QLockFile lock(root.filePath(QStringLiteral(".install.lock")));
    lock.setStaleLockTime(0);
    if (!lock.tryLock()) return false;
    if (installed(backend, runtimeRoot)) return true;

    QTemporaryDir staging(root.filePath(QStringLiteral(".install-XXXXXX")));
    if (!staging.isValid()) return false;
    
    const auto verified = staging.filePath(QStringLiteral("verified.zip"));
    QFile staged(verified);
    if (!staged.open(QIODevice::WriteOnly | QIODevice::NewOnly)) return false;
    QCryptographicHash hash(QCryptographicHash::Sha256);
    while (!archive.atEnd()) {
        const auto chunk = archive.read(1024 * 1024);
        if (chunk.isEmpty() || staged.write(chunk) != chunk.size()) return false;
        hash.addData(chunk);
    }
    if (staged.size() != selected.package.size || !staged.flush() || hash.result().toHex() != selected.sha256) {
        qWarning() << "[Whisper runtime] Archive verification failed" << selected.package.archive;
        return false;
    }
    staged.close();

    const auto tar = QDir(qEnvironmentVariable("SystemRoot")).filePath(QStringLiteral("System32/tar.exe"));
    if (!QFileInfo(tar).isAbsolute() || !QFileInfo(tar).isFile() ||
        !runCommand(tar, {QStringLiteral("-xf"), verified}, staging.path())) {
        qWarning() << "[Whisper runtime] Could not extract verified archive" << selected.package.archive;
        return false;
    }
    const QDir extracted(staging.filePath(QStringLiteral("Release")));
    if (!hasRuntime(extracted, backend) ||
        !runCommand(extracted.filePath(QStringLiteral("whisper-cli.exe")), {QStringLiteral("--help")}, extracted.absolutePath()) ||
        !root.rename(extracted.absolutePath(), runtimeDirectory(runtimeRoot, backend).absolutePath())) {
        qWarning() << "[Whisper runtime] Could not validate or commit runtime" << selected.package.archive;
        return false;
    }
    qInfo() << "[Whisper runtime] Installed" << selected.package.build << selected.package.archive;
    return true;
}

namespace {

const Functions *loadFrom(const QDir &directory, Backend backend, bool &registered)
{
    const auto ggml = openLibrary(directory, QStringLiteral("ggml.dll"));
    const auto whisper = openLibrary(directory, QStringLiteral("whisper.dll"));
    const auto loadBackends = resolve<decltype(&ggml_backend_load_all_from_path)>(ggml, "ggml_backend_load_all_from_path");
    const auto device = resolve<decltype(&ggml_backend_dev_by_type)>(ggml, "ggml_backend_dev_by_type");
    const auto functions = Functions{
        resolve<decltype(Functions::contextParams)>(whisper, "whisper_context_default_params"),
        resolve<decltype(Functions::init)>(whisper, "whisper_init_from_file_with_params"),
        resolve<decltype(Functions::freeContext)>(whisper, "whisper_free"),
        resolve<decltype(Functions::fullParams)>(whisper, "whisper_full_default_params"),
        resolve<decltype(Functions::full)>(whisper, "whisper_full"),
        resolve<decltype(Functions::segments)>(whisper, "whisper_full_n_segments"),
        resolve<decltype(Functions::start)>(whisper, "whisper_full_get_segment_t0"),
        resolve<decltype(Functions::end)>(whisper, "whisper_full_get_segment_t1"),
        resolve<decltype(Functions::text)>(whisper, "whisper_full_get_segment_text"), false
    };
    if (!loadBackends || !device || !functions.contextParams || !functions.init || !functions.freeContext ||
        !functions.fullParams || !functions.full || !functions.segments || !functions.start || !functions.end || !functions.text) {
        if (whisper) FreeLibrary(whisper);
        if (ggml) FreeLibrary(ggml);
        return nullptr;
    }

    
    const auto cudaLibrary = backend == Backend::Cuda ? openLibrary(directory, QStringLiteral("ggml-cuda.dll")) : nullptr;
    loadBackends(directory.absolutePath().toUtf8().constData());
    registered = true;
    if (cudaLibrary) FreeLibrary(cudaLibrary);
    
    if (!device(GGML_BACKEND_DEVICE_TYPE_CPU)) {
        qWarning() << "[Whisper runtime] No CPU backend registered";
        return nullptr;
    }
    static Functions loaded = functions;
    loaded.gpu = backend == Backend::Cuda && device(GGML_BACKEND_DEVICE_TYPE_GPU);
    qInfo() << "[Whisper runtime] Backend loaded" << release(backend).package.archive << "| GPU" << loaded.gpu;
    return &loaded;
}

}

bool available(const char *root)
{
    return installed(Backend::Cpu, root) || (recommended() == Backend::Cuda && installed(Backend::Cuda, root));
}

const Functions *load(const char *root)
{
    static QMutex mutex;
    static const Functions *functions = nullptr;
    static bool registered = false;
    QMutexLocker guard(&mutex);
    if (registered) return functions;

    const QDir directory(QString::fromUtf8(root));
    QLockFile lock(directory.filePath(QStringLiteral(".install.lock")));
    lock.setStaleLockTime(0);
    if (!lock.tryLock()) return nullptr;
    const auto tryLoad = [&](Backend backend) {
        if (!installed(backend, root)) return static_cast<const Functions *>(nullptr);
        const auto usage = openUsageFile(directory, backend, FILE_SHARE_READ);
        if (usage == INVALID_HANDLE_VALUE) return static_cast<const Functions *>(nullptr);
        const auto *runtime = loadFrom(runtimeDirectory(root, backend), backend, registered);
        
        if (!registered) CloseHandle(usage);
        return runtime;
    };
    if (recommended() == Backend::Cuda && installed(Backend::Cuda, root)) {
        functions = tryLoad(Backend::Cuda);
        if (registered) return functions;
        qWarning() << "[Whisper runtime] CUDA library could not load, trying CPU package";
    }
    functions = tryLoad(Backend::Cpu);
    return functions;
}

const Package *package(Backend backend)
{
    return &release(backend).package;
}

std::optional<QString> newerRelease(const QByteArray &response, const Package &package)
{
    const auto releases = QJsonDocument::fromJson(response);
    auto newestDate = QDateTime::fromString(QString::fromLatin1(package.publishedAt), Qt::ISODate);
    if (!releases.isArray() || !newestDate.isValid()) return std::nullopt;

    const auto archive = QString::fromLatin1(package.archive);
    const auto currentTag = QString::fromLatin1(package.build);
    QString newestTag;
    for (const auto &entry : releases.array()) {
        const auto release = entry.toObject();
        const auto tag = release.value(QStringLiteral("tag_name")).toString();
        const auto date = QDateTime::fromString(release.value(QStringLiteral("published_at")).toString(), Qt::ISODate);
        if (release.value(QStringLiteral("draft")).toBool() || tag.isEmpty() ||
            tag == currentTag || !date.isValid() || date <= newestDate) continue;

        for (const auto &entry : release.value(QStringLiteral("assets")).toArray()) {
            const auto asset = entry.toObject();
            if (asset.value(QStringLiteral("name")).toString() == archive &&
                asset.value(QStringLiteral("state")).toString() == QStringLiteral("uploaded")) {
                newestTag = tag;
                newestDate = date;
                break;
            }
        }
    }
    return newestTag;
}

}
