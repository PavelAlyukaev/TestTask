#include "comparison.h"

#include <QDir>
#include <QFileInfo>
#include <QMap>

#include <algorithm>
#include <optional>
#include <utility>

namespace
{
struct FilePair
{
    std::optional<ScanEntry> current;
    std::optional<ScanEntry> saved;
};

int pathDepth(const QString &path)
{
    return path.isEmpty() ? 0 : path.count(QLatin1Char('/')) + 1;
}

QString parentPath(const QString &path)
{
    const qsizetype separator = path.lastIndexOf(QLatin1Char('/'));
    return separator < 0 ? QString{} : path.left(separator);
}

bool relativeRoot(const QString &ancestor, const QString &descendant, QString *relative)
{
    const QString path = QDir::fromNativeSeparators(QDir(ancestor).relativeFilePath(descendant));
    if (path == QStringLiteral(".")) {
        *relative = {};
        return true;
    }
    if (path == QStringLiteral("..") || path.startsWith(QStringLiteral("../"))
        || QDir::isAbsolutePath(path)) {
        return false;
    }
    *relative = path;
    return true;
}

bool rebaseToSubdirectory(const ScanResult &source,
                          const QString &subdirectory,
                          const QString &newRoot,
                          ScanResult *rebased,
                          QString *error)
{
    const ScanEntry *rootSource = nullptr;
    for (const ScanEntry &entry : source.entries) {
        if (entry.isDirectory && entry.relativePath == subdirectory) {
            rootSource = &entry;
            break;
        }
    }
    ScanResult result;
    result.rootPath = newRoot;
    ScanEntry root;
    if (rootSource) {
        root = *rootSource;
    } else {
        root.name = QFileInfo(newRoot).fileName();
        root.isDirectory = true;
    }
    root.relativePath.clear();
    root.parentIndex = -1;
    result.entries.append(root);
    QMap<QString, int> indices;
    indices.insert({}, 0);

    QStringList directoryPaths;
    for (const ScanEntry &entry : source.entries) {
        const QString prefix = subdirectory + QLatin1Char('/');
        if (entry.isDirectory && entry.relativePath.startsWith(prefix)) {
            directoryPaths.append(entry.relativePath);
        }
    }
    std::sort(directoryPaths.begin(), directoryPaths.end(), [](const QString &left, const QString &right) {
        const int leftDepth = pathDepth(left);
        const int rightDepth = pathDepth(right);
        return leftDepth == rightDepth ? left < right : leftDepth < rightDepth;
    });

    for (const QString &oldPath : directoryPaths) {
        const QString newPath = oldPath.mid(subdirectory.size() + 1);
        const QString parent = parentPath(newPath);
        if (!indices.contains(parent)) {
            if (error) {
                *error = QStringLiteral("В сохранённом снимке нарушена структура вложенных папок.");
            }
            return false;
        }
        auto it = std::find_if(source.entries.cbegin(), source.entries.cend(), [&](const ScanEntry &entry) {
            return entry.isDirectory && entry.relativePath == oldPath;
        });
        ScanEntry entry = *it;
        entry.relativePath = newPath;
        entry.parentIndex = indices.value(parent);
        const int newIndex = result.entries.size();
        result.entries.append(std::move(entry));
        indices.insert(newPath, newIndex);
    }

    for (const ScanEntry &sourceEntry : source.entries) {
        const QString prefix = subdirectory + QLatin1Char('/');
        if (sourceEntry.isDirectory || !sourceEntry.relativePath.startsWith(prefix)) {
            continue;
        }
        const QString newPath = sourceEntry.relativePath.mid(subdirectory.size() + 1);
        const QString parent = parentPath(newPath);
        if (!indices.contains(parent)) {
            if (error) {
                *error = QStringLiteral("В сохранённом снимке для файла «%1» не найдена папка.")
                             .arg(sourceEntry.relativePath);
            }
            return false;
        }
        ScanEntry entry = sourceEntry;
        entry.relativePath = newPath;
        entry.parentIndex = indices.value(parent);
        result.entries.append(std::move(entry));
    }
    result.fileCount = root.fileCount;
    result.totalSizeBytes = root.totalSizeBytes;
    *rebased = std::move(result);
    return true;
}
} // namespace

bool alignScansForComparison(const ScanResult &current,
                             const ScanResult &saved,
                             ScanResult *alignedCurrent,
                             ScanResult *alignedSaved,
                             QString *error)
{
    if (error) {
        error->clear();
    }
    if (!alignedCurrent || !alignedSaved || current.entries.isEmpty() || saved.entries.isEmpty()) {
        if (error) {
            *error = QStringLiteral("Для сравнения нужны текущий и сохранённый снимки.");
        }
        return false;
    }

    const QString currentRoot = QDir::cleanPath(current.rootPath);
    const QString savedRoot = QDir::cleanPath(saved.rootPath);
    if (QString::compare(currentRoot, savedRoot, Qt::CaseInsensitive) == 0) {
        *alignedCurrent = current;
        *alignedSaved = saved;
        return true;
    }

    QString relative;
    if (relativeRoot(savedRoot, currentRoot, &relative)) {
        *alignedCurrent = current;
        return rebaseToSubdirectory(saved, relative, currentRoot, alignedSaved, error);
    }
    if (relativeRoot(currentRoot, savedRoot, &relative)) {
        *alignedSaved = saved;
        return rebaseToSubdirectory(current, relative, savedRoot, alignedCurrent, error);
    }

    if (error) {
        *error = QStringLiteral("Выбранные папки не совпадают и не вложены друг в друга.");
    }
    return false;
}

ScanResult compareScans(const ScanResult &current, const ScanResult &saved, ComparisonSummary *summary)
{
    ComparisonSummary changes;
    ScanResult result;
    ScanResult alignedCurrent;
    ScanResult alignedSaved;
    if (!alignScansForComparison(current, saved, &alignedCurrent, &alignedSaved, &result.error)) {
        if (summary) {
            *summary = changes;
        }
        return result;
    }
    result.rootPath = alignedCurrent.rootPath;

    QMap<QString, ScanEntry> directories;
    QMap<QString, FilePair> files;
    for (const ScanEntry &entry : alignedCurrent.entries) {
        if (entry.isDirectory) {
            directories.insert(entry.relativePath, entry);
        } else {
            files[entry.relativePath].current = entry;
        }
    }
    for (const ScanEntry &entry : alignedSaved.entries) {
        if (entry.isDirectory) {
            if (!directories.contains(entry.relativePath)) {
                ScanEntry oldDirectory = entry;
                oldDirectory.fileCount = 0;
                oldDirectory.totalSizeBytes = 0;
                directories.insert(entry.relativePath, oldDirectory);
            }
        } else {
            files[entry.relativePath].saved = entry;
        }
    }

    QStringList directoryPaths = directories.keys();
    std::sort(directoryPaths.begin(), directoryPaths.end(), [](const QString &left, const QString &right) {
        const int leftDepth = pathDepth(left);
        const int rightDepth = pathDepth(right);
        return leftDepth == rightDepth ? left < right : leftDepth < rightDepth;
    });

    QMap<QString, int> directoryIndices;
    for (const QString &path : directoryPaths) {
        ScanEntry entry = directories.value(path);
        if (path.isEmpty()) {
            entry.parentIndex = -1;
        } else {
            const QString parent = parentPath(path);
            if (!directoryIndices.contains(parent)) {
                result.error = QStringLiteral("Не удалось построить дерево папок при сравнении.");
                return result;
            }
            entry.parentIndex = directoryIndices.value(parent);
        }
        directoryIndices.insert(path, result.entries.size());
        result.entries.append(std::move(entry));
    }

    for (auto it = files.cbegin(); it != files.cend(); ++it) {
        const QString path = it.key();
        const FilePair &pair = it.value();
        const QString parent = parentPath(path);
        if (!directoryIndices.contains(parent)) {
            result.error = QStringLiteral("Не удалось найти папку файла «%1» при сравнении.").arg(path);
            return result;
        }

        ScanEntry entry;
        if (pair.current) {
            entry = *pair.current;
            if (!pair.saved) {
                entry.status = QStringLiteral("Новый");
                ++changes.added;
            } else if (pair.current->sizeBytes != pair.saved->sizeBytes) {
                entry.status = QStringLiteral("Изменён размер");
                entry.previousSizeBytes = pair.saved->sizeBytes;
                ++changes.resized;
            } else {
                entry.status = QStringLiteral("Без изменений");
            }
        } else {
            entry = *pair.saved;
            entry.status = QStringLiteral("Удалён");
            ++changes.removed;
        }
        entry.parentIndex = directoryIndices.value(parent);
        result.entries.append(std::move(entry));
    }

    result.fileCount = alignedCurrent.fileCount;
    result.totalSizeBytes = alignedCurrent.totalSizeBytes;
    if (summary) {
        *summary = changes;
    }
    return result;
}
