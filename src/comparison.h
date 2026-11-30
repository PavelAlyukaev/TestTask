#pragma once

#include "scanner.h"

struct ComparisonSummary
{
    qint64 added = 0;
    qint64 removed = 0;
    qint64 resized = 0;
};

bool alignScansForComparison(const ScanResult &current,
                             const ScanResult &saved,
                             ScanResult *alignedCurrent,
                             ScanResult *alignedSaved,
                             QString *error = nullptr);

ScanResult compareScans(const ScanResult &current,
                        const ScanResult &saved,
                        ComparisonSummary *summary = nullptr);
