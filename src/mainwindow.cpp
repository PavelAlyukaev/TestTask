#include "mainwindow.h"

#include "comparison.h"
#include "scanner.h"
#include "snapshotrepository.h"

#include <QFileDialog>
#include <QComboBox>
#include <QColor>
#include <QHash>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QSplitter>
#include <QPushButton>
#include <QStackedWidget>
#include <QStringList>
#include <QStatusBar>
#include <QThread>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <atomic>
#include <utility>

namespace
{
void configureTree(QTreeWidget *tree, bool compact = false)
{
    if (compact) {
        tree->setColumnCount(3);
        tree->setHeaderLabels({QStringLiteral("Имя / путь"),
                               QStringLiteral("Размер / содержимое"),
                               QStringLiteral("Различие")});
    } else {
        tree->setColumnCount(5);
        tree->setHeaderLabels({QStringLiteral("Имя"),
                               QStringLiteral("Размер файла"),
                               QStringLiteral("Файлов в папке"),
                               QStringLiteral("Общий размер"),
                               QStringLiteral("Различие")});
    }
    tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int column = 1; column < tree->columnCount(); ++column) {
        tree->header()->setSectionResizeMode(column, QHeaderView::ResizeToContents);
    }
    tree->header()->setStretchLastSection(false);
    tree->setMinimumWidth(0);
    tree->setUniformRowHeights(true);
}

QString formatSize(qint64 bytes)
{
    static const QStringList units = {QStringLiteral("Б"),
                                      QStringLiteral("КБ"),
                                      QStringLiteral("МБ"),
                                      QStringLiteral("ГБ"),
                                      QStringLiteral("ТБ")};
    double value = static_cast<double>(bytes);
    int unit = 0;
    while (value >= 1024.0 && unit < 4) {
        value /= 1024.0;
        ++unit;
    }
    if (unit == 0) {
        return QStringLiteral("%1 Б").arg(bytes);
    }
    return QStringLiteral("%1 %2").arg(value, 0, 'f', 2).arg(units[unit]);
}

void populateTree(QTreeWidget *tree,
                  const ScanResult &scan,
                  const QHash<QString, QString> &differences,
                  bool savedSide)
{
    tree->clear();
    QList<QTreeWidgetItem *> items;
    items.reserve(scan.entries.size());
    for (qsizetype index = 0; index < scan.entries.size(); ++index) {
        const ScanEntry &entry = scan.entries.at(index);
        auto *item = entry.parentIndex < 0
            ? new QTreeWidgetItem(tree)
            : new QTreeWidgetItem(items.at(entry.parentIndex));
        item->setText(0, entry.name);
        if (entry.isDirectory) {
            if (tree->columnCount() == 3) {
                item->setText(1, QStringLiteral("%1 файлов · %2")
                                      .arg(entry.fileCount)
                                      .arg(formatSize(entry.totalSizeBytes)));
            } else {
                item->setText(2, QString::number(entry.fileCount));
                item->setText(3, formatSize(entry.totalSizeBytes));
            }
        } else {
            item->setText(1, formatSize(entry.sizeBytes));
            QString status = differences.value(entry.relativePath);
            if ((savedSide && status == QStringLiteral("Новый"))
                || (!savedSide && status == QStringLiteral("Удалён"))) {
                status.clear();
            }
            if (status == QStringLiteral("Без изменений")) {
                status.clear();
            }
            item->setText(tree->columnCount() == 3 ? 2 : 4, status);

            const bool changed = status == QStringLiteral("Новый")
                || status == QStringLiteral("Удалён")
                || status == QStringLiteral("Изменён размер");
            if (changed) {
                const QColor foreground(QStringLiteral("#a40000"));
                const QColor background(QStringLiteral("#ffe2e2"));
                for (int column = 0; column < tree->columnCount(); ++column) {
                    item->setForeground(column, foreground);
                    item->setBackground(column, background);
                }
            }
        }
        items.append(item);
    }
    if (!items.isEmpty()) {
        tree->expandItem(items.first());
    }
}
} // namespace

class ScanWorker final : public QThread
{
public:
    explicit ScanWorker(QString rootPath, QObject *parent = nullptr)
        : QThread(parent), m_rootPath(std::move(rootPath))
    {
    }

    void requestCancel()
    {
        m_cancelled.store(true);
    }

    const ScanResult &result() const
    {
        return m_result;
    }

protected:
    void run() override
    {
        m_result = FileScanner::scan(m_rootPath, &m_cancelled);
    }

private:
    QString m_rootPath;
    std::atomic_bool m_cancelled = false;
    ScanResult m_result;
};

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
{
    setWindowTitle(QStringLiteral("База данных файлов"));
    resize(1080, 700);
    setMinimumSize(900, 560);

    auto *central = new QWidget(this);
    auto *layout = new QVBoxLayout(central);
    layout->setContentsMargins(8, 8, 8, 8);
    layout->setSpacing(6);
    auto *scanToolbar = new QHBoxLayout;
    auto *snapshotToolbar = new QHBoxLayout;
    auto *scanButton = new QPushButton(QStringLiteral("Выбрать папку и сканировать…"), central);
    m_saveButton = new QPushButton(QStringLiteral("Сохранить снимок"), central);
    m_saveButton->setEnabled(false);
    m_snapshotList = new QComboBox(central);
    m_snapshotList->setMinimumWidth(360);
    m_loadButton = new QPushButton(QStringLiteral("Загрузить снимок"), central);
    m_loadButton->setEnabled(false);
    m_compareButton = new QPushButton(QStringLiteral("Сравнить с текущим"), central);
    m_compareButton->setEnabled(false);
    auto *refreshButton = new QPushButton(QStringLiteral("Обновить список"), central);
    m_summary = new QLabel(QStringLiteral("Выберите папку для сканирования."), central);
    m_tree = new QTreeWidget(central);
    configureTree(m_tree);

    m_comparisonPane = new QWidget(central);
    auto *comparisonLayout = new QHBoxLayout(m_comparisonPane);
    auto *comparisonSplitter = new QSplitter(Qt::Horizontal, m_comparisonPane);
    auto *savedPanel = new QWidget(comparisonSplitter);
    auto *savedLayout = new QVBoxLayout(savedPanel);
    savedLayout->addWidget(new QLabel(QStringLiteral("Сохранённый снимок"), savedPanel));
    m_savedTree = new QTreeWidget(savedPanel);
    configureTree(m_savedTree, true);
    savedLayout->addWidget(m_savedTree);

    auto *currentPanel = new QWidget(comparisonSplitter);
    auto *currentLayout = new QVBoxLayout(currentPanel);
    currentLayout->addWidget(new QLabel(QStringLiteral("Текущее состояние"), currentPanel));
    m_comparisonCurrentTree = new QTreeWidget(currentPanel);
    configureTree(m_comparisonCurrentTree, true);
    currentLayout->addWidget(m_comparisonCurrentTree);
    comparisonSplitter->addWidget(savedPanel);
    comparisonSplitter->addWidget(currentPanel);
    comparisonSplitter->setStretchFactor(0, 1);
    comparisonSplitter->setStretchFactor(1, 1);
    comparisonLayout->addWidget(comparisonSplitter);

    m_viewStack = new QStackedWidget(central);
    m_viewStack->addWidget(m_tree);
    m_viewStack->addWidget(m_comparisonPane);
    m_viewStack->setCurrentWidget(m_tree);

    scanToolbar->addWidget(scanButton);
    scanToolbar->addWidget(m_saveButton);
    scanToolbar->addWidget(m_summary, 1);
    snapshotToolbar->addWidget(new QLabel(QStringLiteral("Сохранённый снимок:"), central));
    snapshotToolbar->addWidget(m_snapshotList, 1);
    snapshotToolbar->addWidget(m_loadButton);
    snapshotToolbar->addWidget(m_compareButton);
    snapshotToolbar->addWidget(refreshButton);
    layout->addLayout(scanToolbar);
    layout->addLayout(snapshotToolbar);
    layout->addWidget(m_viewStack, 1);
    setCentralWidget(central);
    statusBar()->showMessage(QStringLiteral("Готово"));

    m_repository = new SnapshotRepository;
    QString databaseError;
    if (!m_repository->open(&databaseError)) {
        m_saveButton->setToolTip(QStringLiteral("Сохранение недоступно: %1").arg(databaseError));
        statusBar()->showMessage(QStringLiteral("База данных недоступна"));
        QMessageBox::critical(this, QStringLiteral("Ошибка базы данных"), databaseError);
        delete m_repository;
        m_repository = nullptr;
    } else {
        refreshSnapshotList();
    }

    connect(scanButton, &QPushButton::clicked, this, [this] { chooseAndScanFolder(); });
    connect(m_saveButton, &QPushButton::clicked, this, [this] { saveCurrentScan(); });
    connect(m_loadButton, &QPushButton::clicked, this, [this] { loadSelectedSnapshot(); });
    connect(m_compareButton, &QPushButton::clicked, this, [this] { compareWithSelectedSnapshot(); });
    connect(refreshButton, &QPushButton::clicked, this, [this] { refreshSnapshotList(); });
    connect(m_snapshotList, &QComboBox::currentIndexChanged, this, [this] {
        updateSnapshotActions();
    });
}

MainWindow::~MainWindow()
{
    if (m_worker && m_worker->isRunning()) {
        m_worker->requestCancel();
        m_worker->wait();
    }
    delete m_repository;
}

void MainWindow::chooseAndScanFolder()
{
    if (m_worker) {
        return;
    }

    const QString path = QFileDialog::getExistingDirectory(
        this, QStringLiteral("Выберите папку для сканирования"));
    if (path.isEmpty()) {
        return;
    }

    m_tree->clear();
    m_currentScan = ScanResult{};
    m_hasCurrentScan = false;
    updateSnapshotActions();
    m_summary->setText(QStringLiteral("Сканирование…"));
    statusBar()->showMessage(QStringLiteral("Сканирование папки: %1").arg(path));

    m_worker = new ScanWorker(path, this);
    connect(m_worker, &QThread::finished, this, [this] {
        showScanResult();
        m_worker->deleteLater();
        m_worker = nullptr;
    });
    m_worker->start();
}

void MainWindow::showScanResult()
{
    const ScanResult result = m_worker->result();
    if (!result.error.isEmpty()) {
        m_summary->setText(QStringLiteral("Сканирование не выполнено."));
        statusBar()->showMessage(QStringLiteral("Ошибка сканирования"));
        QMessageBox::warning(this, QStringLiteral("Ошибка сканирования"), result.error);
        return;
    }

    displayScanResult(result, true);
    if (!result.warnings.isEmpty()) {
        QString details = result.warnings.mid(0, 8).join(QLatin1Char('\n'));
        if (result.warnings.size() > 8) {
            details += QStringLiteral("\n…и ещё %1 предупреждений.").arg(result.warnings.size() - 8);
        }
        QMessageBox::warning(this,
                             QStringLiteral("Сканирование завершено с предупреждениями"),
                             QStringLiteral("Пропущено элементов: %1\n%2")
                                 .arg(result.warnings.size())
                                 .arg(details));
    }
}

void MainWindow::displayScanResult(const ScanResult &result, bool isCurrentState)
{
    m_viewStack->setCurrentWidget(m_tree);
    if (isCurrentState) {
        m_currentScan = result;
        m_hasCurrentScan = true;
    }
    updateSnapshotActions();

    populateTree(m_tree, result, {}, false);
    m_summary->setText(QStringLiteral("Файлов: %1    Общий размер: %2")
                          .arg(result.fileCount)
                          .arg(formatSize(result.totalSizeBytes)));
    statusBar()->showMessage(QStringLiteral("Открыта папка: %1").arg(result.rootPath));
}

void MainWindow::saveCurrentScan()
{
    if (!m_hasCurrentScan || !m_repository || !m_repository->isOpen()) {
        return;
    }

    qint64 scanId = 0;
    QString error;
    if (!m_repository->saveScan(m_currentScan, &scanId, &error)) {
        QMessageBox::critical(this, QStringLiteral("Не удалось сохранить снимок"), error);
        return;
    }

    statusBar()->showMessage(QStringLiteral("Снимок №%1 сохранён").arg(scanId));
    refreshSnapshotList(scanId);
    QMessageBox::information(this,
                             QStringLiteral("Снимок сохранён"),
                             QStringLiteral("Сканирование сохранено в базе данных.\n%1")
                                 .arg(m_repository->databasePath()));
}

void MainWindow::refreshSnapshotList(qint64 selectedId)
{
    if (!m_repository || !m_repository->isOpen()) {
        return;
    }
    QList<SnapshotInfo> snapshots;
    QString error;
    if (!m_repository->listScans(&snapshots, &error)) {
        QMessageBox::critical(this, QStringLiteral("Не удалось прочитать список снимков"), error);
        return;
    }

    m_snapshotList->clear();
    for (const SnapshotInfo &snapshot : snapshots) {
        const QString label = QStringLiteral("№%1 | %2 | %3")
                                  .arg(snapshot.id)
                                  .arg(snapshot.scannedAt)
                                  .arg(snapshot.rootPath);
        m_snapshotList->addItem(label, QVariant::fromValue<qlonglong>(snapshot.id));
    }
    if (selectedId != 0) {
        const int index = m_snapshotList->findData(QVariant::fromValue<qlonglong>(selectedId));
        if (index >= 0) {
            m_snapshotList->setCurrentIndex(index);
        }
    }
    m_loadButton->setEnabled(!snapshots.isEmpty());
    statusBar()->showMessage(QStringLiteral("Сохранённых снимков: %1").arg(snapshots.size()));
}

void MainWindow::loadSelectedSnapshot()
{
    if (!m_repository || !m_repository->isOpen() || m_snapshotList->currentIndex() < 0) {
        return;
    }
    const qint64 scanId = m_snapshotList->currentData().toLongLong();
    ScanResult loaded;
    QString error;
    if (!m_repository->loadScan(scanId, &loaded, &error)) {
        QMessageBox::critical(this, QStringLiteral("Не удалось загрузить снимок"), error);
        return;
    }
    displayScanResult(loaded, false);
    statusBar()->showMessage(QStringLiteral("Загружен снимок №%1 от %2")
                                 .arg(scanId)
                                 .arg(m_snapshotList->currentText()));
}

void MainWindow::compareWithSelectedSnapshot()
{
    if (!m_hasCurrentScan || !m_repository || !m_repository->isOpen() || m_snapshotList->currentIndex() < 0) {
        return;
    }
    const qint64 scanId = m_snapshotList->currentData().toLongLong();
    ScanResult saved;
    QString error;
    if (!m_repository->loadScan(scanId, &saved, &error)) {
        QMessageBox::critical(this, QStringLiteral("Не удалось загрузить снимок для сравнения"), error);
        return;
    }

    ScanResult alignedCurrent;
    ScanResult alignedSaved;
    if (!alignScansForComparison(m_currentScan, saved, &alignedCurrent, &alignedSaved, &error)) {
        QMessageBox::warning(this, QStringLiteral("Папки нельзя сравнить"), error);
        return;
    }

    ComparisonSummary changes;
    const ScanResult comparison = compareScans(alignedCurrent, alignedSaved, &changes);
    if (!comparison.error.isEmpty()) {
        QMessageBox::critical(this, QStringLiteral("Не удалось сравнить снимки"), comparison.error);
        return;
    }

    QHash<QString, QString> differences;
    for (const ScanEntry &entry : comparison.entries) {
        if (!entry.isDirectory && !entry.status.isEmpty()) {
            differences.insert(entry.relativePath, entry.status);
        }
    }
    populateTree(m_savedTree, alignedSaved, differences, true);
    populateTree(m_comparisonCurrentTree, alignedCurrent, differences, false);
    m_viewStack->setCurrentWidget(m_comparisonPane);
    m_summary->setText(QStringLiteral("Новых: %1    Удалено: %2    Изменён размер: %3    Текущий объём: %4")
                          .arg(changes.added)
                          .arg(changes.removed)
                          .arg(changes.resized)
                          .arg(formatSize(alignedCurrent.totalSizeBytes)));
    statusBar()->showMessage(QStringLiteral("Сравнение выполнено со снимком №%1").arg(scanId));
}

void MainWindow::updateSnapshotActions()
{
    const bool hasSelection = m_snapshotList && m_snapshotList->currentIndex() >= 0;
    const bool databaseReady = m_repository && m_repository->isOpen();
    if (m_saveButton) {
        m_saveButton->setEnabled(databaseReady && m_hasCurrentScan);
    }
    if (m_loadButton) {
        m_loadButton->setEnabled(databaseReady && hasSelection);
    }
    if (m_compareButton) {
        m_compareButton->setEnabled(databaseReady && m_hasCurrentScan && hasSelection);
    }
}
