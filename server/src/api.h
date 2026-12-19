#pragma once

#include "account.h"
#include "api_result.h"
#include "database.h"
#include "health.h"
#include "login.h"
#include "posts.h"
#include "request_limits.h"

#include <QByteArray>
#include <QHttpServer>
#include <QHttpServerResponse>
#include <QString>
#include <QUrlQuery>

struct ApiRequest {
    QByteArray authorization;
    QByteArray body;
    QByteArray contentType;
    QByteArray idempotencyKey;
    QUrlQuery query;
    RequestInfo info;
};

class Api {
public:
    Api(QString databaseUrl, const QString& publicUrl, QByteArray cursorSecret, QString mediaRoot, SendLimits limits = {},
        RequestLimits requestLimits = {}, ClientAddress clientAddress = {});

    bool validate(QString* error = nullptr) const;
    bool registerRoutes(QHttpServer& server);

private:
    ApiRequest captureRequest(const QHttpServerRequest& request) const;
    // Empty while the request is within every limit.
    std::optional<ApiResult> overLimit(const RequestInfo& request) const;
    bool resolveActiveAccount(
        const ApiRequest& request,
        PgConnection& connection,
        Account& account,
        ApiResult& error) const;

    QHttpServerResponse handleHealth(const ApiRequest& request);
    QHttpServerResponse handleWelcomePage(const ApiRequest& request);
    QHttpServerResponse handleCreateChallenge(const ApiRequest& request);
    QHttpServerResponse handleJoin(const ApiRequest& request);
    QHttpServerResponse handleSignIn(const ApiRequest& request);
    QHttpServerResponse handleSignOut(const ApiRequest& request);
    QHttpServerResponse handleGetMe(const ApiRequest& request);
    QHttpServerResponse handleDeleteAccount(const ApiRequest& request);
    QHttpServerResponse handleCreateInvitation(const ApiRequest& request);
    QHttpServerResponse handleListInvitations(const ApiRequest& request);
    QHttpServerResponse handlePreviewInvitation(const ApiRequest& request);
    QHttpServerResponse handleAcceptInvitation(const ApiRequest& request);
    QHttpServerResponse handleCancelInvitation(const QString& invitationId, const ApiRequest& request);
    QHttpServerResponse handleListFriends(const ApiRequest& request);
    QHttpServerResponse handleRemoveFriend(const QString& accountId, const ApiRequest& request);
    QHttpServerResponse handleListBlocks(const ApiRequest& request);
    QHttpServerResponse handleBlockAccount(const ApiRequest& request);
    QHttpServerResponse handleUnblockAccount(const QString& accountId, const ApiRequest& request);
    QHttpServerResponse handleSendPost(const ApiRequest& request);
    QHttpServerResponse handleListReceivedPosts(const ApiRequest& request);
    QHttpServerResponse handleListSentPosts(const ApiRequest& request);
    QHttpServerResponse handleGetPost(const QString& postId, const ApiRequest& request);
    QHttpServerResponse handleGetPostPreview(const QString& postId, const ApiRequest& request);
    QHttpServerResponse handleGetPostMedia(const QString& postId, const ApiRequest& request);
    QHttpServerResponse handleHidePost(const QString& postId, const ApiRequest& request);
    QHttpServerResponse handleRetractPost(const QString& postId, const ApiRequest& request);

    static QHttpServerResponse toResponse(const ApiResult& result);

    QString databaseUrl_;
    QByteArray cursorSecret_;
    QString mediaRoot_;
    LoginService login_;
    PostService posts_;
    RequestLimits requestLimits_;
    ClientAddress clientAddress_;
    HealthChecks healthChecks_;
};
