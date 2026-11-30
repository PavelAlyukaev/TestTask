#pragma once

#include "scanner.h"

#include <QString>

struct sqlite3;

struct SnapshotInfo
{
    qint64 id = 0;
    QString rootPath;
    QString scannedAt;
};

class SnapshotRepository final
{
public:
    SnapshotRepository();
    ~SnapshotRepository();

    SnapshotRepository(const SnapshotRepository &) = delete;
    SnapshotRepository &operator=(const SnapshotRepository &) = delete;

    bool open(QString *error = nullptr);
    bool isOpen() const;
    QString databasePath() const;
    bool saveScan(const ScanResult &scan, qint64 *scanId, QString *error = nullptr);
    bool listScans(QList<SnapshotInfo> *snapshots, QString *error = nullptr) const;
    bool loadScan(qint64 scanId, ScanResult *scan, QString *error = nullptr) const;

private:
    QString m_databasePath;
    sqlite3 *m_database = nullptr;
};
