#include "snapshotrepository.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QStandardPaths>
#include <QVector>

#include <sqlite3.h>

namespace
{
void setError(QString *target, const QString &message)
{
    if (target) {
        *target = message;
    }
}

QString sqliteError(sqlite3 *database, const QString &context)
{
    const QString detail = database
        ? QString::fromUtf8(sqlite3_errmsg(database))
        : QStringLiteral("неизвестная ошибка SQLite");
    return QStringLiteral("%1: %2").arg(context, detail);
}

bool execute(sqlite3 *database, const char *sql, QString *error)
{
    char *message = nullptr;
    const int result = sqlite3_exec(database, sql, nullptr, nullptr, &message);
    if (result == SQLITE_OK) {
        return true;
    }

    const QString detail = message
        ? QString::fromUtf8(message)
        : QString::fromUtf8(sqlite3_errmsg(database));
    sqlite3_free(message);
    setError(error, QStringLiteral("Ошибка SQLite: %1").arg(detail));
    return false;
}

bool prepare(sqlite3 *database, const char *sql, sqlite3_stmt **statement, QString *error)
{
    const int result = sqlite3_prepare_v2(database, sql, -1, statement, nullptr);
    if (result == SQLITE_OK) {
        return true;
    }
    setError(error, sqliteError(database, QStringLiteral("Не удалось подготовить SQL-запрос")));
    return false;
}

bool bindText(sqlite3_stmt *statement, int index, const QString &value)
{
    const QByteArray utf8 = value.toUtf8();
    return sqlite3_bind_text(statement, index, utf8.constData(), utf8.size(), SQLITE_TRANSIENT) == SQLITE_OK;
}

bool finishStatement(sqlite3_stmt *statement, sqlite3 *database, const QString &context, QString *error)
{
    const int result = sqlite3_step(statement);
    if (result == SQLITE_DONE) {
        return true;
    }
    setError(error, sqliteError(database, context));
    return false;
}

void resetStatement(sqlite3_stmt *statement)
{
    sqlite3_reset(statement);
    sqlite3_clear_bindings(statement);
}

QString textColumn(sqlite3_stmt *statement, int column)
{
    const auto *text = reinterpret_cast<const char *>(sqlite3_column_text(statement, column));
    const int length = sqlite3_column_bytes(statement, column);
    return QString::fromUtf8(text ? text : "", length);
}
} // namespace

SnapshotRepository::SnapshotRepository()
{
    const QString appDataPath = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    m_databasePath = QDir(appDataPath).filePath(QStringLiteral("file_database.sqlite"));
}

SnapshotRepository::~SnapshotRepository()
{
    if (m_database) {
        sqlite3_close_v2(m_database);
        m_database = nullptr;
    }
}

bool SnapshotRepository::open(QString *error)
{
    if (error) {
        error->clear();
    }
    if (m_database) {
        return true;
    }
    const QString dataDirectory = QFileInfo(m_databasePath).absolutePath();
    if (!QDir().mkpath(dataDirectory)) {
        setError(error, QStringLiteral("Не удалось создать каталог для базы данных: %1")
                             .arg(dataDirectory));
        return false;
    }

    const QByteArray pathUtf8 = m_databasePath.toUtf8();
    const int openResult = sqlite3_open_v2(pathUtf8.constData(),
                                           &m_database,
                                           SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX,
                                           nullptr);
    if (openResult != SQLITE_OK) {
        setError(error, sqliteError(m_database, QStringLiteral("Не удалось открыть базу данных %1")
                                                  .arg(m_databasePath)));
        if (m_database) {
            sqlite3_close_v2(m_database);
            m_database = nullptr;
        }
        return false;
    }

    sqlite3_extended_result_codes(m_database, 1);
    if (!execute(m_database, "PRAGMA foreign_keys = ON", error)) {
        return false;
    }

    QFile schemaFile(QStringLiteral(":/sql/001_initial_schema.sql"));
    if (!schemaFile.open(QIODevice::ReadOnly | QIODevice::Text)) {
        setError(error, QStringLiteral("Не удалось прочитать SQL-схему: %1").arg(schemaFile.errorString()));
        return false;
    }
    const QByteArray schema = schemaFile.readAll();
    return execute(m_database, schema.constData(), error);
}

bool SnapshotRepository::isOpen() const
{
    return m_database != nullptr;
}

QString SnapshotRepository::databasePath() const
{
    return m_databasePath;
}

bool SnapshotRepository::saveScan(const ScanResult &scan, qint64 *scanId, QString *error)
{
    if (error) {
        error->clear();
    }
    if (!m_database) {
        setError(error, QStringLiteral("База данных не открыта."));
        return false;
    }
    if (scan.entries.isEmpty() || scan.rootPath.isEmpty()) {
        setError(error, QStringLiteral("Нет данных сканирования для сохранения."));
        return false;
    }
    if (!execute(m_database, "BEGIN IMMEDIATE TRANSACTION", error)) {
        return false;
    }

    sqlite3_stmt *insertScan = nullptr;
    sqlite3_stmt *insertDirectory = nullptr;
    sqlite3_stmt *insertFile = nullptr;
    bool success = prepare(m_database,
                           "INSERT INTO scans(root_path, scanned_at) VALUES (?, ?)",
                           &insertScan,
                           error)
        && prepare(m_database,
                   "INSERT INTO scan_directories(scan_id, parent_id, relative_path, name) VALUES (?, ?, ?, ?)",
                   &insertDirectory,
                   error)
        && prepare(m_database,
                   "INSERT INTO scan_files(scan_id, directory_id, relative_path, name, size_bytes) "
                   "VALUES (?, ?, ?, ?, ?)",
                   &insertFile,
                   error);

    qint64 newScanId = 0;
    if (success) {
        const QString scannedAt = QDateTime::currentDateTime().toString(Qt::ISODateWithMs);
        success = bindText(insertScan, 1, scan.rootPath)
            && bindText(insertScan, 2, scannedAt)
            && finishStatement(insertScan, m_database, QStringLiteral("Не удалось сохранить сканирование"), error);
        if (!success) {
            setError(error, sqliteError(m_database, QStringLiteral("Не удалось связать параметры сканирования")));
        }
        if (success) {
            newScanId = static_cast<qint64>(sqlite3_last_insert_rowid(m_database));
        }
    }

    QVector<qint64> directoryIds(scan.entries.size(), 0);
    for (qsizetype index = 0; success && index < scan.entries.size(); ++index) {
        const ScanEntry &entry = scan.entries.at(index);
        if (entry.isDirectory) {
            success = sqlite3_bind_int64(insertDirectory, 1, newScanId) == SQLITE_OK;
            if (success && entry.parentIndex < 0) {
                success = sqlite3_bind_null(insertDirectory, 2) == SQLITE_OK;
            } else if (success && entry.parentIndex < directoryIds.size()) {
                success = sqlite3_bind_int64(insertDirectory, 2, directoryIds.at(entry.parentIndex)) == SQLITE_OK;
            } else {
                success = false;
            }
            success = success
                && bindText(insertDirectory, 3, entry.relativePath)
                && bindText(insertDirectory, 4, entry.name);
            if (success) {
                success = finishStatement(insertDirectory,
                                          m_database,
                                          QStringLiteral("Не удалось сохранить папку «%1»").arg(entry.name),
                                          error);
            } else {
                setError(error, sqliteError(m_database, QStringLiteral("Не удалось связать параметры папки")));
            }
            if (success) {
                directoryIds[index] = static_cast<qint64>(sqlite3_last_insert_rowid(m_database));
            }
            resetStatement(insertDirectory);
            continue;
        }

        if (entry.parentIndex < 0 || entry.parentIndex >= directoryIds.size()
            || directoryIds.at(entry.parentIndex) == 0) {
            setError(error, QStringLiteral("Нарушена структура сканирования у файла «%1».").arg(entry.name));
            success = false;
            break;
        }
        success = sqlite3_bind_int64(insertFile, 1, newScanId) == SQLITE_OK
            && sqlite3_bind_int64(insertFile, 2, directoryIds.at(entry.parentIndex)) == SQLITE_OK
            && bindText(insertFile, 3, entry.relativePath)
            && bindText(insertFile, 4, entry.name)
            && sqlite3_bind_int64(insertFile, 5, static_cast<sqlite3_int64>(entry.sizeBytes)) == SQLITE_OK;
        if (success) {
            success = finishStatement(insertFile,
                                      m_database,
                                      QStringLiteral("Не удалось сохранить файл «%1»").arg(entry.name),
                                      error);
        } else {
            setError(error, sqliteError(m_database, QStringLiteral("Не удалось связать параметры файла")));
        }
        resetStatement(insertFile);
    }

    if (insertScan) {
        sqlite3_finalize(insertScan);
    }
    if (insertDirectory) {
        sqlite3_finalize(insertDirectory);
    }
    if (insertFile) {
        sqlite3_finalize(insertFile);
    }

    if (!success) {
        execute(m_database, "ROLLBACK", nullptr);
        return false;
    }
    if (!execute(m_database, "COMMIT", error)) {
        execute(m_database, "ROLLBACK", nullptr);
        return false;
    }
    if (scanId) {
        *scanId = newScanId;
    }
    return true;
}

bool SnapshotRepository::listScans(QList<SnapshotInfo> *snapshots, QString *error) const
{
    if (error) {
        error->clear();
    }
    if (!m_database || !snapshots) {
        setError(error, QStringLiteral("Нет открытой базы данных или списка для чтения."));
        return false;
    }

    sqlite3_stmt *statement = nullptr;
    if (!prepare(m_database,
                 "SELECT id, root_path, scanned_at FROM scans ORDER BY scanned_at DESC, id DESC",
                 &statement,
                 error)) {
        return false;
    }

    snapshots->clear();
    int result = SQLITE_OK;
    while ((result = sqlite3_step(statement)) == SQLITE_ROW) {
        SnapshotInfo snapshot;
        snapshot.id = static_cast<qint64>(sqlite3_column_int64(statement, 0));
        snapshot.rootPath = textColumn(statement, 1);
        snapshot.scannedAt = textColumn(statement, 2);
        snapshots->append(std::move(snapshot));
    }
    sqlite3_finalize(statement);
    if (result != SQLITE_DONE) {
        setError(error, sqliteError(m_database, QStringLiteral("Не удалось загрузить список снимков")));
        return false;
    }
    return true;
}

bool SnapshotRepository::loadScan(qint64 scanId, ScanResult *scan, QString *error) const
{
    if (error) {
        error->clear();
    }
    if (!m_database || !scan) {
        setError(error, QStringLiteral("Нет открытой базы данных или результата для загрузки."));
        return false;
    }

    sqlite3_stmt *metadata = nullptr;
    if (!prepare(m_database, "SELECT root_path FROM scans WHERE id = ?", &metadata, error)) {
        return false;
    }
    sqlite3_bind_int64(metadata, 1, static_cast<sqlite3_int64>(scanId));
    const int metadataResult = sqlite3_step(metadata);
    if (metadataResult != SQLITE_ROW) {
        sqlite3_finalize(metadata);
        if (metadataResult == SQLITE_DONE) {
            setError(error, QStringLiteral("Сохранённое сканирование №%1 не найдено.").arg(scanId));
        } else {
            setError(error, sqliteError(m_database, QStringLiteral("Не удалось прочитать снимок")));
        }
        return false;
    }
    ScanResult loaded;
    loaded.rootPath = textColumn(metadata, 0);
    sqlite3_finalize(metadata);

    sqlite3_stmt *directories = nullptr;
    if (!prepare(m_database,
                 "SELECT id, parent_id, relative_path, name FROM scan_directories "
                 "WHERE scan_id = ? ORDER BY length(relative_path), relative_path",
                 &directories,
                 error)) {
        return false;
    }
    sqlite3_bind_int64(directories, 1, static_cast<sqlite3_int64>(scanId));
    QHash<qint64, int> directoryIndices;
    int result = SQLITE_OK;
    while ((result = sqlite3_step(directories)) == SQLITE_ROW) {
        const qint64 directoryId = static_cast<qint64>(sqlite3_column_int64(directories, 0));
        ScanEntry entry;
        entry.relativePath = textColumn(directories, 2);
        entry.name = textColumn(directories, 3);
        entry.isDirectory = true;
        if (sqlite3_column_type(directories, 1) != SQLITE_NULL) {
            const qint64 parentId = static_cast<qint64>(sqlite3_column_int64(directories, 1));
            const auto parent = directoryIndices.constFind(parentId);
            if (parent == directoryIndices.cend()) {
                sqlite3_finalize(directories);
                setError(error, QStringLiteral("В сохранённом снимке нарушена связь между папками."));
                return false;
            }
            entry.parentIndex = parent.value();
        }
        directoryIndices.insert(directoryId, loaded.entries.size());
        loaded.entries.append(std::move(entry));
    }
    sqlite3_finalize(directories);
    if (result != SQLITE_DONE) {
        setError(error, sqliteError(m_database, QStringLiteral("Не удалось загрузить папки снимка")));
        return false;
    }
    if (loaded.entries.isEmpty()) {
        setError(error, QStringLiteral("В снимке №%1 отсутствует корневая папка.").arg(scanId));
        return false;
    }

    sqlite3_stmt *files = nullptr;
    if (!prepare(m_database,
                 "SELECT directory_id, relative_path, name, size_bytes FROM scan_files "
                 "WHERE scan_id = ? ORDER BY relative_path",
                 &files,
                 error)) {
        return false;
    }
    sqlite3_bind_int64(files, 1, static_cast<sqlite3_int64>(scanId));
    while ((result = sqlite3_step(files)) == SQLITE_ROW) {
        const qint64 directoryId = static_cast<qint64>(sqlite3_column_int64(files, 0));
        const auto parent = directoryIndices.constFind(directoryId);
        if (parent == directoryIndices.cend()) {
            sqlite3_finalize(files);
            setError(error, QStringLiteral("В сохранённом снимке найдены файлы без папки."));
            return false;
        }
        ScanEntry entry;
        entry.relativePath = textColumn(files, 1);
        entry.name = textColumn(files, 2);
        entry.sizeBytes = static_cast<qint64>(sqlite3_column_int64(files, 3));
        entry.totalSizeBytes = entry.sizeBytes;
        entry.fileCount = 1;
        entry.parentIndex = parent.value();
        loaded.entries.append(std::move(entry));
    }
    sqlite3_finalize(files);
    if (result != SQLITE_DONE) {
        setError(error, sqliteError(m_database, QStringLiteral("Не удалось загрузить файлы снимка")));
        return false;
    }

    for (qsizetype index = loaded.entries.size(); index-- > 1;) {
        const ScanEntry &entry = loaded.entries.at(index);
        if (entry.parentIndex < 0 || entry.parentIndex >= index) {
            setError(error, QStringLiteral("В сохранённом снимке нарушен порядок папок."));
            return false;
        }
        ScanEntry &parent = loaded.entries[entry.parentIndex];
        if (entry.fileCount > 0) {
            parent.fileCount += entry.fileCount;
        }
        parent.totalSizeBytes += entry.totalSizeBytes;
    }
    loaded.fileCount = loaded.entries.first().fileCount;
    loaded.totalSizeBytes = loaded.entries.first().totalSizeBytes;
    *scan = std::move(loaded);
    return true;
}
