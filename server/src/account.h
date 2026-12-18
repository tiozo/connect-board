#pragma once

#include "api_result.h"
#include "database.h"

#include <QString>

struct Account {
    QString id;
    QString displayName;
    QString createdAt;
};

// Ends access at once, erases the nickname and login key, and queues the pictures for removal.
ApiResult deleteAccount(PgConnection& connection, const Account& caller);
