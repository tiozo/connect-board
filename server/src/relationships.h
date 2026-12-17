#pragma once

#include "api_result.h"
#include "database.h"
#include "identity.h"

class QString;

ApiResult createInvitation(PgConnection& connection, const Account& caller);
ApiResult listInvitations(PgConnection& connection, const Account& caller);
ApiResult previewInvitation(PgConnection& connection, const Account& caller, const QString& code);
ApiResult acceptInvitation(PgConnection& connection, const Account& caller, const QString& code);
ApiResult cancelInvitation(PgConnection& connection, const Account& caller, const QString& invitationId);
ApiResult listFriends(PgConnection& connection, const Account& caller);
ApiResult removeFriend(PgConnection& connection, const Account& caller, const QString& accountId);
ApiResult listBlocks(PgConnection& connection, const Account& caller);
ApiResult blockAccount(PgConnection& connection, const Account& caller, const QString& accountId);
ApiResult unblockAccount(PgConnection& connection, const Account& caller, const QString& accountId);
bool canSendNow(PgConnection& connection, const QString& senderId, const QString& recipientId);
bool lockAndAuthorizeSend(PgConnection& connection, const QString& senderId, const QString& recipientId);
