#pragma once

#include <QHash>
#include <QHostAddress>
#include <QList>
#include <QMutex>
#include <QPair>
#include <QString>
#include <chrono>
#include <memory>
#include <optional>
#include <vector>

// What a limit can judge a request by. Each request is checked twice: first without an account,
// before any other work, and again once the account is known.
struct RequestInfo {
    QByteArray method;
    QString path;
    QString address;
    QString accountId;
};

struct LimitHit {
    QString message;
    int retryAfterSeconds = 0;
};

// Allows a number of requests per period. To add a limit, derive a class and list it in
// defaultRequestLimits(). Counts live in memory only: no addresses are stored, and a restart
// starts them again.
class RequestLimit {
public:
    using Clock = std::chrono::steady_clock;

    virtual ~RequestLimit() = default;
    std::optional<LimitHit> check(const RequestInfo& request, Clock::time_point now = Clock::now());

protected:
    RequestLimit(int allowed, std::chrono::seconds period);
    // Who the request counts against. Empty when this limit does not apply to it.
    virtual QString subject(const RequestInfo& request) const = 0;
    virtual QString message() const;

private:
    struct Count {
        Clock::time_point start;
        int used = 0;
    };

    const int allowed_;
    const std::chrono::seconds period_;
    QMutex mutex_;
    QHash<QString, Count> counts_;
    Clock::time_point lastSweep_;
};

// Every request from one address, including ones with made-up session tokens.
class AddressLimit final : public RequestLimit {
public:
    explicit AddressLimit(int allowed = 1200);

protected:
    QString subject(const RequestInfo& request) const override;
};

class ChallengeLimit final : public RequestLimit {
public:
    explicit ChallengeLimit(int allowed = 40);

protected:
    QString subject(const RequestInfo& request) const override;
};

class JoinLimit final : public RequestLimit {
public:
    explicit JoinLimit(int allowed = 10);

protected:
    QString subject(const RequestInfo& request) const override;
    QString message() const override;
};

class SignInLimit final : public RequestLimit {
public:
    explicit SignInLimit(int allowed = 30);

protected:
    QString subject(const RequestInfo& request) const override;
};

class InviteLimit final : public RequestLimit {
public:
    explicit InviteLimit(int allowed = 10);

protected:
    QString subject(const RequestInfo& request) const override;
    QString message() const override;
};

class AccountLimit final : public RequestLimit {
public:
    explicit AccountLimit(int allowed = 300);

protected:
    QString subject(const RequestInfo& request) const override;
};

using RequestLimits = std::vector<std::unique_ptr<RequestLimit>>;
RequestLimits defaultRequestLimits();

// Finds who really sent a request. Behind a proxy or tunnel every connection comes from the proxy,
// which names the visitor in X-Forwarded-For. Anyone can send that header, so it only counts when
// the connection comes from a trusted proxy.
class ClientAddress {
public:
    // Takes addresses or networks, such as "127.0.0.1,172.16.0.0/12". Null when one is invalid.
    static std::optional<ClientAddress> fromSetting(const QString& trustedProxies);

    QString resolve(const QHostAddress& peer, const QByteArray& forwardedFor) const;

private:
    bool isTrusted(const QHostAddress& address) const;

    QList<QPair<QHostAddress, int>> trusted_;
};
