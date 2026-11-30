#include "scanner.h"

#include <QDir>
#include <QFileInfo>
#include <QFileInfoList>

#include <limits>

namespace
{
void addSaturated(qint64 &target, qint64 value)
{
    if (value > 0 && target > std::numeric_limits<qint64>::max() - value) {
        target = std::numeric_limits<qint64>::max();
    } else {
        target += value;
    }
}

int depthOf(const QString &path)
{
    if (path.isEmpty()) {
        return 0;
    }
    return path.count(QLatin1Char('/')) + 1;
}

void scanDirectory(const QString &rootPath,
                   const QString &relativePath,
                   int parentIndex,
                   ScanResult &result,
                   const std::atomic_bool *cancelRequested)
{
    if (cancelRequested && cancelRequested->load()) {
        return;
    }

    const QString absolutePath = relativePath.isEmpty()
        ? rootPath
        : QDir(rootPath).filePath(relativePath);
    QDir directory(absolutePath);
    if (!directory.exists()) {
        result.warnings.append(QStringLiteral("Папка недоступна: %1").arg(absolutePath));
        return;
    }
    if (!directory.isReadable()) {
        result.warnings.append(QStringLiteral("Нет доступа к папке: %1").arg(absolutePath));
        return;
    }

    const QFileInfoList children = directory.entryInfoList(
        QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System,
        QDir::Name | QDir::DirsFirst);

    for (const QFileInfo &info : children) {
        if (cancelRequested && cancelRequested->load()) {
            return;
        }
        if (info.isSymLink()) {
            continue;
        }

        const QString childRelativePath = relativePath.isEmpty()
            ? info.fileName()
            : relativePath + QLatin1Char('/') + info.fileName();
        const bool isDirectory = info.isDir();

        ScanEntry entry;
        entry.relativePath = childRelativePath;
        entry.name = info.fileName();
        entry.isDirectory = isDirectory;
        entry.parentIndex = parentIndex;
        if (!isDirectory) {
            if (!info.isFile() || !info.isReadable()) {
                result.warnings.append(QStringLiteral("Файл недоступен: %1").arg(info.filePath()));
                continue;
            }
            entry.sizeBytes = info.size();
            entry.totalSizeBytes = entry.sizeBytes;
            entry.fileCount = 1;
        }

        const int entryIndex = result.entries.size();
        result.entries.append(entry);
        if (isDirectory) {
            scanDirectory(rootPath, childRelativePath, entryIndex, result, cancelRequested);
        }
    }
}
} // namespace

ScanResult FileScanner::scan(const QString &rootPath, const std::atomic_bool *cancelRequested)
{
    ScanResult result;
    const QFileInfo rootInfo(rootPath);
    if (!rootInfo.exists() || !rootInfo.isDir() || rootInfo.isSymLink()) {
        result.error = QStringLiteral("Выбранный путь не является доступной папкой.");
        return result;
    }

    result.rootPath = QDir::cleanPath(rootInfo.absoluteFilePath());
    ScanEntry root;
    root.name = rootInfo.fileName().isEmpty() ? result.rootPath : rootInfo.fileName();
    root.isDirectory = true;
    result.entries.append(root);
    scanDirectory(result.rootPath, {}, 0, result, cancelRequested);

    if (cancelRequested && cancelRequested->load()) {
        result.error = QStringLiteral("Сканирование отменено.");
        result.entries.clear();
        return result;
    }

    for (qsizetype i = result.entries.size(); i-- > 1;) {
        const ScanEntry &entry = result.entries.at(i);
        ScanEntry &parent = result.entries[entry.parentIndex];
        addSaturated(parent.totalSizeBytes, entry.totalSizeBytes);
        addSaturated(parent.fileCount, entry.fileCount);
    }
    result.totalSizeBytes = result.entries.first().totalSizeBytes;
    result.fileCount = result.entries.first().fileCount;
    return result;
}
