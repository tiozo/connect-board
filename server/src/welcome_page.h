#pragma once

#include "api_result.h"

#include <QString>

// The link a friend receives. The code follows #, which browsers keep to themselves.
QString inviteLink(const QString& serverUrl, const QString& code);

// What opens when a friend taps that link. The page reads the code in the browser.
ApiResult welcomePage();
