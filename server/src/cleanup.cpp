#include "cleanup.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSet>

#include <utility>

namespace {

bool fail(QString* error, const QString& message) {
    if (error) {
        *error = message;
    }
    return false;
}

}

bool runCleanup(PgConnection& connection, const MediaStorage& storage, CleanupSummary* summary, QString* error) {
    if (storage.root().isEmpty()) {
        return fail(error, QStringLiteral("Media storage root is not configured."));
    }

    CleanupSummary result;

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

    {
        PgTransaction transaction(connection);
        if (!transaction.ok()) {
            return fail(error, QStringLiteral("Unable to start cleanup transaction."));
        }

        PgResult pending = connection.execParams(
            QByteArrayLiteral("SELECT j.id::text, m.id::text, m.storage_key, m.preview_storage_key FROM media_purge_jobs j JOIN media m ON m.id = j.media_id WHERE j.completed_at IS NULL ORDER BY j.id FOR UPDATE OF j, m SKIP LOCKED"));
        if (!pending.ok()) {
            return fail(error, QStringLiteral("Unable to load pending purge jobs."));
        }

        for (int row = 0; row < pending.rows(); ++row) {
            const QString jobId = pending.value(row, 0);
            const QString mediaId = pending.value(row, 1);
            const QString storageKey = pending.value(row, 2);
            const QString previewKey = pending.value(row, 3);
            if (!storage.remove(storageKey) || !storage.remove(previewKey)) {
                transaction.rollback();
                return fail(error, QStringLiteral("Unable to remove media objects."));
            }
            PgResult purged = connection.execParams(
                QByteArrayLiteral("UPDATE media SET purged_at = COALESCE(purged_at, now()) WHERE id = $1::uuid"),
                {mediaId.toUtf8()});
            if (!purged.ok()) {
                return fail(error, QStringLiteral("Unable to mark media purged."));
            }
            PgResult completed = connection.execParams(
                QByteArrayLiteral("UPDATE media_purge_jobs SET completed_at = now() WHERE id = $1::uuid"),
                {jobId.toUtf8()});
            if (!completed.ok()) {
                return fail(error, QStringLiteral("Unable to complete purge job."));
            }
            ++result.jobsCompleted;
        }

        if (!transaction.commit()) {
            return fail(error, QStringLiteral("Unable to commit cleanup transaction."));
        }
    }

    PgResult references = connection.execParams(
        QByteArrayLiteral("SELECT storage_key FROM media WHERE purged_at IS NULL UNION SELECT preview_storage_key FROM media WHERE purged_at IS NULL"));
    if (!references.ok()) {
        return fail(error, QStringLiteral("Unable to load referenced media keys."));
    }
    QSet<QString> activeKeys;
    for (int row = 0; row < references.rows(); ++row) {
        activeKeys.insert(references.value(row, 0));
    }

    QDir root(storage.root());
    if (root.exists()) {
        const QDateTime cutoff = QDateTime::currentDateTimeUtc().addSecs(-24 * 60 * 60);
        const QFileInfoList files = root.entryInfoList(QDir::Files | QDir::Hidden);
        for (const QFileInfo& file : files) {
            if (activeKeys.contains(file.fileName())) {
                continue;
            }
            if (file.lastModified().toUTC() > cutoff) {
                continue;
            }
            if (QFile::remove(file.absoluteFilePath())) {
                ++result.orphanFilesRemoved;
            }
        }
    }

    if (summary) {
        *summary = result;
    }
    return true;
}
