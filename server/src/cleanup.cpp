#include "cleanup.h"

#include "account.h"
#include "retention.h"

#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QSet>
#include <QStringList>

#include <memory>
#include <vector>

namespace {

constexpr int kPostBatch = 1000;
constexpr int kFileBatch = 200;

// One kind of thing cleanup removes. To remove something new, derive a class and list it in
// runCleanup().
class CleanupTask {
public:
    virtual ~CleanupTask() = default;
    virtual bool run(PgConnection& connection, CleanupSummary* summary, QString* error) const = 0;
};

bool fail(QString* error, const QString& message) {
    if (error) {
        *error = message;
    }
    return false;
}

QByteArray uuidArray(const QStringList& ids) {
    return QByteArrayLiteral("{") + ids.join(QLatin1Char(',')).toLatin1() + QByteArrayLiteral("}");
}

// Deleting the post and queueing its picture is one statement, so neither happens alone.
class ExpiredPosts final : public CleanupTask {
public:
    bool run(PgConnection& connection, CleanupSummary* summary, QString* error) const override {
        while (true) {
            PgResult expired = connection.execParams(
                QByteArrayLiteral("WITH batch AS (SELECT p.id FROM posts p WHERE ") + kPostIsExpired
                    + QByteArrayLiteral(" ORDER BY p.created_at LIMIT $1::int FOR UPDATE SKIP LOCKED), "
                        "gone AS (DELETE FROM posts p USING batch WHERE p.id = batch.id RETURNING p.media_id), "
                        "marked AS (UPDATE media SET purge_requested_at = COALESCE(purge_requested_at, now()) WHERE id IN (SELECT media_id FROM gone) RETURNING id), "
                        "queued AS (INSERT INTO media_purge_jobs (media_id, reason) SELECT id, 'expired' FROM marked "
                        "ON CONFLICT (media_id) WHERE completed_at IS NULL DO UPDATE SET reason = 'expired') "
                        "SELECT count(*) FROM gone"),
                {QByteArray::number(kPostBatch)});
            if (!expired.ok() || expired.rows() != 1) {
                return fail(error, QStringLiteral("Unable to delete expired posts."));
            }
            const int count = expired.value(0, 0).toInt();
            summary->postsExpired += count;
            if (count < kPostBatch) {
                return true;
            }
        }
    }
};

// A lost device leaves an account nobody can delete, so unused ones go by themselves.
class UnusedAccounts final : public CleanupTask {
public:
    bool run(PgConnection& connection, CleanupSummary* summary, QString* error) const override {
        // One at a time, so someone who signs in meanwhile keeps their account.
        while (true) {
            PgResult unused = connection.execParams(
                QByteArrayLiteral("SELECT id::text FROM accounts WHERE ") + kAccountIsUnused
                + QByteArrayLiteral(" ORDER BY last_used_at LIMIT 1"));
            if (!unused.ok()) {
                return fail(error, QStringLiteral("Unable to find unused accounts."));
            }
            if (unused.rows() == 0) {
                return true;
            }
            if (deleteAccount(connection, {unused.value(0, 0), {}, {}}).status != 204) {
                return fail(error, QStringLiteral("Unable to delete an unused account."));
            }
            ++summary->accountsRemoved;
        }
    }
};

class ExpiredLogins final : public CleanupTask {
public:
    bool run(PgConnection& connection, CleanupSummary*, QString* error) const override {
        const bool removed = connection.execParams(QByteArrayLiteral("DELETE FROM login_challenges WHERE expires_at <= now()")).ok()
            && connection.execParams(QByteArrayLiteral("DELETE FROM sessions WHERE expires_at <= now()")).ok();
        return removed || fail(error, QStringLiteral("Unable to delete expired logins."));
    }
};

// A used invitation would otherwise keep who invited whom, even after the friendship ends.
class FinishedInvitations final : public CleanupTask {
public:
    bool run(PgConnection& connection, CleanupSummary*, QString* error) const override {
        return connection.execParams(QByteArrayLiteral(
                   "DELETE FROM invitations WHERE accepted_at IS NOT NULL OR canceled_at IS NOT NULL OR expires_at <= now()")).ok()
            || fail(error, QStringLiteral("Unable to delete finished invitations."));
    }
};

class AbandonedUploads final : public CleanupTask {
public:
    bool run(PgConnection& connection, CleanupSummary*, QString* error) const override {
        PgResult stale = connection.execParams(
            QByteArrayLiteral("UPDATE media SET abandoned_at = COALESCE(abandoned_at, now()), purge_requested_at = COALESCE(purge_requested_at, now()) WHERE attached_at IS NULL AND abandoned_at IS NULL AND purged_at IS NULL AND uploaded_at <= now() - interval '24 hours'"));
        if (!stale.ok()) {
            return fail(error, QStringLiteral("Unable to schedule stale uploads."));
        }

        PgResult explicitAbandoned = connection.execParams(
            QByteArrayLiteral("UPDATE media SET purge_requested_at = COALESCE(purge_requested_at, now()) WHERE abandoned_at IS NOT NULL AND purged_at IS NULL"));
        if (!explicitAbandoned.ok()) {
            return fail(error, QStringLiteral("Unable to mark abandoned media."));
        }

        PgResult scheduled = connection.execParams(
            QByteArrayLiteral("INSERT INTO media_purge_jobs (media_id, reason, requested_at, due_at) SELECT m.id, 'abandoned_upload', now(), now() + interval '24 hours' FROM media m WHERE m.abandoned_at IS NOT NULL AND m.purged_at IS NULL AND NOT EXISTS (SELECT 1 FROM media_purge_jobs j WHERE j.media_id = m.id AND j.completed_at IS NULL) ON CONFLICT DO NOTHING"));
        if (!scheduled.ok()) {
            return fail(error, QStringLiteral("Unable to schedule abandoned upload purge jobs."));
        }
        return true;
    }
};

class PurgeFiles final : public CleanupTask {
public:
    explicit PurgeFiles(const MediaStorage& storage)
        : storage_(storage) {}
    bool run(PgConnection& connection, CleanupSummary* summary, QString* error) const override {
        bool allRemoved = true;
        QString lastJob = QStringLiteral("00000000-0000-0000-0000-000000000000");
        while (true) {
            PgTransaction transaction(connection);
            if (!transaction.ok()) {
                return fail(error, QStringLiteral("Unable to start cleanup transaction."));
            }
            PgResult pending = connection.execParams(
                QByteArrayLiteral("SELECT j.id::text, m.id::text, m.storage_key, m.preview_storage_key, j.reason = 'expired' FROM media_purge_jobs j JOIN media m ON m.id = j.media_id WHERE j.completed_at IS NULL AND j.id > $1::uuid ORDER BY j.id LIMIT $2::int FOR UPDATE OF j, m SKIP LOCKED"),
                {lastJob.toUtf8(), QByteArray::number(kFileBatch)});
            if (!pending.ok()) {
                return fail(error, QStringLiteral("Unable to load pending purge jobs."));
            }
            if (pending.rows() == 0) {
                break;
            }
            lastJob = pending.value(pending.rows() - 1, 0);

            // While the post still exists its media row is kept, marked as purged. Nothing is kept
            // once the post has expired.
            QStringList purgedJobs;
            QStringList purgedMedia;
            QStringList expiredMedia;
            for (int row = 0; row < pending.rows(); ++row) {
                if (!storage_.remove(pending.value(row, 2)) || !storage_.remove(pending.value(row, 3))) {
                    allRemoved = false;
                    continue;
                }
                ++summary->jobsCompleted;
                if (pending.value(row, 4) == QStringLiteral("t")) {
                    expiredMedia.append(pending.value(row, 1));
                } else {
                    purgedJobs.append(pending.value(row, 0));
                    purgedMedia.append(pending.value(row, 1));
                }
            }

            const bool saved = connection.execParams(
                    QByteArrayLiteral("UPDATE media SET purged_at = COALESCE(purged_at, now()) WHERE id = ANY($1::uuid[])"),
                    {uuidArray(purgedMedia)}).ok()
                && connection.execParams(
                    QByteArrayLiteral("UPDATE media_purge_jobs SET completed_at = now() WHERE id = ANY($1::uuid[])"),
                    {uuidArray(purgedJobs)}).ok()
                && connection.execParams(
                    QByteArrayLiteral("DELETE FROM media_purge_jobs WHERE media_id = ANY($1::uuid[])"),
                    {uuidArray(expiredMedia)}).ok()
                && connection.execParams(
                    QByteArrayLiteral("DELETE FROM media WHERE id = ANY($1::uuid[])"),
                    {uuidArray(expiredMedia)}).ok();
            if (!saved || !transaction.commit()) {
                return fail(error, QStringLiteral("Unable to record removed media."));
            }
        }
        return allRemoved || fail(error, QStringLiteral("Unable to remove media objects."));
    }

private:
    const MediaStorage& storage_;
};

}

bool runCleanup(PgConnection& connection, const MediaStorage& storage, CleanupSummary* summary, QString* error) {
    if (storage.root().isEmpty()) {
        return fail(error, QStringLiteral("Media storage root is not configured."));
    }
    // Files go last, because the tasks before it add to the queue.
    std::vector<std::unique_ptr<CleanupTask>> tasks;
    tasks.push_back(std::make_unique<ExpiredPosts>());
    tasks.push_back(std::make_unique<UnusedAccounts>());
    tasks.push_back(std::make_unique<ExpiredLogins>());
    tasks.push_back(std::make_unique<FinishedInvitations>());
    tasks.push_back(std::make_unique<AbandonedUploads>());
    tasks.push_back(std::make_unique<PurgeFiles>(storage));
    for (const auto& task : tasks) {
        if (!task->run(connection, summary, error)) {
            return false;
        }
    }
    return true;
}

bool removeOrphanFiles(PgConnection& connection, const MediaStorage& storage, CleanupSummary* summary, QString* error) {
    if (storage.root().isEmpty()) {
        return fail(error, QStringLiteral("Media storage root is not configured."));
    }
    PgResult references = connection.execParams(
        QByteArrayLiteral("SELECT storage_key FROM media WHERE purged_at IS NULL UNION ALL SELECT preview_storage_key FROM media WHERE purged_at IS NULL"));
    if (!references.ok()) {
        return fail(error, QStringLiteral("Unable to load referenced media keys."));
    }
    QSet<QString> activeKeys;
    activeKeys.reserve(references.rows());
    for (int row = 0; row < references.rows(); ++row) {
        activeKeys.insert(references.value(row, 0));
    }

    const QDateTime cutoff = QDateTime::currentDateTimeUtc().addSecs(-24 * 60 * 60);
    QDirIterator files(storage.root(), QDir::Files | QDir::Hidden);
    while (files.hasNext()) {
        const QFileInfo file = files.nextFileInfo();
        if (!activeKeys.contains(file.fileName()) && file.lastModified().toUTC() <= cutoff
            && QFile::remove(file.absoluteFilePath())) {
            ++summary->orphanFilesRemoved;
        }
    }
    return true;
}
