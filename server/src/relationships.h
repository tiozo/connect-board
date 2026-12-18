#pragma once

#include "api_result.h"
#include "database.h"
#include "account.h"

class QString;

ApiResult createInvitation(PgConnection& connection, const Account& caller);
ApiResult listInvitations(PgConnection& connection, const Account& caller);
ApiResult previewInvitation(PgConnection& connection, const Account& caller, const QString& code);
ApiResult acceptInvitation(PgConnection& connection, const Account& caller, const QString& code);
// Uses up a code inside the caller's transaction, for someone who is joining. A code made on the
// server adds no friend. The transaction must be rolled back unless the status is 201.
ApiResult redeemInvitationToJoin(PgConnection& connection, const Account& joiner, const QString& code);
// Makes a code on the server, so the first person can join. Empty on failure.
QString createServerInvitation(PgConnection& connection);
ApiResult cancelInvitation(PgConnection& connection, const Account& caller, const QString& invitationId);
ApiResult listFriends(PgConnection& connection, const Account& caller);
ApiResult removeFriend(PgConnection& connection, const Account& caller, const QString& accountId);
ApiResult listBlocks(PgConnection& connection, const Account& caller);
ApiResult blockAccount(PgConnection& connection, const Account& caller, const QString& accountId);
ApiResult unblockAccount(PgConnection& connection, const Account& caller, const QString& accountId);
bool canSendNow(PgConnection& connection, const QString& senderId, const QString& recipientId);
bool lockAndAuthorizeSend(PgConnection& connection, const QString& senderId, const QString& recipientId);
