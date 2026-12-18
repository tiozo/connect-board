#pragma once

#include <QByteArray>

// Posts exist for 24 hours. Reads stop at exactly that age; cleanup deletes them soon after.
// Both conditions expect the posts table under the alias "p".
inline const QByteArray kPostIsLive = QByteArrayLiteral("p.created_at > now() - interval '24 hours'");
inline const QByteArray kPostIsExpired = QByteArrayLiteral("p.created_at <= now() - interval '24 hours'");

// Accounts are deleted when nobody has signed in for this long.
inline const QByteArray kAccountIsUnused = QByteArrayLiteral("deleted_at IS NULL AND last_used_at <= now() - interval '90 days'");
