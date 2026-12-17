#pragma once

#include "database.h"
#include "media.h"

#include <QString>

struct CleanupSummary {
    int jobsCompleted = 0;
    int abandonedScheduled = 0;
    int orphanFilesRemoved = 0;
};

bool runCleanup(PgConnection& connection, const MediaStorage& storage, CleanupSummary* summary, QString* error = nullptr);
