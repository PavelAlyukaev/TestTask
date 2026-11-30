#pragma once

#include "scanner.h"

#include <QMainWindow>

class QTreeWidget;
class QLabel;
class QPushButton;
class QComboBox;
class QWidget;
class QStackedWidget;
class ScanWorker;
class SnapshotRepository;

class MainWindow final : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;

private:
    void chooseAndScanFolder();
    void showScanResult();
    void displayScanResult(const ScanResult &result, bool isCurrentState);
    void saveCurrentScan();
    void refreshSnapshotList(qint64 selectedId = 0);
    void loadSelectedSnapshot();
    void compareWithSelectedSnapshot();
    void updateSnapshotActions();

    QTreeWidget *m_tree = nullptr;
    QWidget *m_comparisonPane = nullptr;
    QStackedWidget *m_viewStack = nullptr;
    QTreeWidget *m_savedTree = nullptr;
    QTreeWidget *m_comparisonCurrentTree = nullptr;
    QLabel *m_summary = nullptr;
    QPushButton *m_saveButton = nullptr;
    QPushButton *m_loadButton = nullptr;
    QPushButton *m_compareButton = nullptr;
    QComboBox *m_snapshotList = nullptr;
    ScanWorker *m_worker = nullptr;
    SnapshotRepository *m_repository = nullptr;
    ScanResult m_currentScan;
    bool m_hasCurrentScan = false;
};
