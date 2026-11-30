#pragma once

#include <QList>
#include <QString>

#include <atomic>

struct ScanEntry
{
    QString relativePath;
    QString name;
    bool isDirectory = false;
    qint64 sizeBytes = 0;
    qint64 previousSizeBytes = -1;
    qint64 totalSizeBytes = 0;
    qint64 fileCount = 0;
    int parentIndex = -1;
    QString status;
};

struct ScanResult
{
    QString rootPath;
    QList<ScanEntry> entries;
    qint64 fileCount = 0;
    qint64 totalSizeBytes = 0;
    QStringList warnings;
    QString error;
};

class FileScanner final
{
public:
    static ScanResult scan(const QString &rootPath, const std::atomic_bool *cancelRequested = nullptr);
};
