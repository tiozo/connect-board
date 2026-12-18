#include "request_limits.h"

#include <QMutexLocker>

#include <algorithm>

using namespace std::chrono_literals;

namespace {

QString addressWhen(const RequestInfo& request, bool applies) {
    return applies && request.accountId.isEmpty() ? request.address : QString();
}

bool isPost(const RequestInfo& request, const QString& path) {
    return request.method == QByteArrayLiteral("POST") && request.path == path;
}

// IPv4 can arrive written as IPv6.
QHostAddress plainAddress(const QHostAddress& address) {
    bool isIpv4 = false;
    const quint32 ipv4 = address.toIPv4Address(&isIpv4);
    return isIpv4 ? QHostAddress(ipv4) : address;
}

}

RequestLimit::RequestLimit(int allowed, std::chrono::seconds period)
    : allowed_(allowed)
    , period_(period) {}

QString RequestLimit::message() const {
    return QStringLiteral("Too many requests. Wait a moment and try again.");
}

std::optional<LimitHit> RequestLimit::check(const RequestInfo& request, Clock::time_point now) {
    const QString who = subject(request);
    if (who.isEmpty()) {
        return std::nullopt;
    }
    const QMutexLocker lock(&mutex_);
    if (now - lastSweep_ >= period_) {
        counts_.removeIf([&](const auto& entry) { return now - entry.value().start >= period_; });
        lastSweep_ = now;
    }
    Count& count = counts_[who];
    if (count.used == 0 || now - count.start >= period_) {
        count = {now, 0};
    }
    if (count.used >= allowed_) {
        const auto left = std::chrono::ceil<std::chrono::seconds>(count.start + period_ - now);
        return LimitHit{message(), static_cast<int>(left.count())};
    }
    ++count.used;
    return std::nullopt;
}

AddressLimit::AddressLimit(int allowed)
    : RequestLimit(allowed, 1min) {}

QString AddressLimit::subject(const RequestInfo& request) const {
    return addressWhen(request, true);
}

ChallengeLimit::ChallengeLimit(int allowed)
    : RequestLimit(allowed, 10min) {}

QString ChallengeLimit::subject(const RequestInfo& request) const {
    return addressWhen(request, isPost(request, QStringLiteral("/v1/auth/challenges")));
}

JoinLimit::JoinLimit(int allowed)
    : RequestLimit(allowed, 1h) {}

QString JoinLimit::subject(const RequestInfo& request) const {
    return addressWhen(request, isPost(request, QStringLiteral("/v1/auth/join")));
}

QString JoinLimit::message() const {
    return QStringLiteral("Too many attempts to join. Try again in an hour.");
}

SignInLimit::SignInLimit(int allowed)
    : RequestLimit(allowed, 10min) {}

QString SignInLimit::subject(const RequestInfo& request) const {
    return addressWhen(request, isPost(request, QStringLiteral("/v1/auth/sign-in")));
}

InviteLimit::InviteLimit(int allowed)
    : RequestLimit(allowed, 24h) {}

QString InviteLimit::subject(const RequestInfo& request) const {
    return isPost(request, QStringLiteral("/v1/invitations")) ? request.accountId : QString();
}

QString InviteLimit::message() const {
    return QStringLiteral("You have made the most invite codes allowed in 24 hours. Try again later.");
}

AccountLimit::AccountLimit(int allowed)
    : RequestLimit(allowed, 1min) {}

QString AccountLimit::subject(const RequestInfo& request) const {
    return request.accountId;
}

RequestLimits defaultRequestLimits() {
    RequestLimits limits;
    limits.push_back(std::make_unique<AddressLimit>());
    limits.push_back(std::make_unique<ChallengeLimit>());
    limits.push_back(std::make_unique<JoinLimit>());
    limits.push_back(std::make_unique<SignInLimit>());
    limits.push_back(std::make_unique<AccountLimit>());
    limits.push_back(std::make_unique<InviteLimit>());
    return limits;
}

std::optional<ClientAddress> ClientAddress::fromSetting(const QString& trustedProxies) {
    ClientAddress result;
    const QStringList entries = trustedProxies.split(QLatin1Char(','), Qt::SkipEmptyParts);
    for (const QString& entry : entries) {
        const auto subnet = QHostAddress::parseSubnet(entry.trimmed());
        if (subnet.first.isNull() || subnet.second < 0) {
            return std::nullopt;
        }
        result.trusted_.append(subnet);
    }
    return result;
}

bool ClientAddress::isTrusted(const QHostAddress& address) const {
    for (const auto& subnet : trusted_) {
        if (address.isInSubnet(subnet)) {
            return true;
        }
    }
    return false;
}

QString ClientAddress::resolve(const QHostAddress& peer, const QByteArray& forwardedFor) const {
    QHostAddress client = plainAddress(peer);
    // Each proxy adds the address it saw at the end. Only entries added by our own proxies are
    // true, so this walks back from the end and stops at the first address that isn't one.
    const QList<QByteArray> hops = forwardedFor.split(',');
    for (auto hop = hops.crbegin(); hop != hops.crend() && isTrusted(client); ++hop) {
        const QHostAddress next(QString::fromLatin1(hop->trimmed()));
        if (next.isNull()) {
            break;
        }
        client = plainAddress(next);
    }
    if (client.protocol() == QAbstractSocket::IPv6Protocol) {
        // One home usually has a whole /64, so a single IPv6 address means little.
        Q_IPV6ADDR bytes = client.toIPv6Address();
        std::fill(bytes.c + 8, bytes.c + 16, quint8(0));
        client = QHostAddress(bytes);
    }
    return client.toString();
}
