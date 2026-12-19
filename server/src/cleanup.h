#pragma once

#include "database.h"
#include "media.h"

#include <QString>

struct CleanupSummary {
    int postsExpired = 0;
    int accountsRemoved = 0;
    int jobsCompleted = 0;
    int orphanFilesRemoved = 0;
};

// Deletes expired posts, accounts unused for 90 days, expired logins and finished invitations, then the files of
// everything waiting in media_purge_jobs. Cost depends on
// how much has expired, not on how much is stored, so it can run often. Files that cannot be
// removed stay queued; the rest of the queue is still processed and the call reports failure.
bool runCleanup(PgConnection& connection, const MediaStorage& storage, CleanupSummary* summary, QString* error = nullptr);

// Removes files that no media row refers to. Reads the whole media folder, so run it about daily.
bool removeOrphanFiles(PgConnection& connection, const MediaStorage& storage, CleanupSummary* summary, QString* error = nullptr);
