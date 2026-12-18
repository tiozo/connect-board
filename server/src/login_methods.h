#pragma once

#include <QByteArray>
#include <QString>

// What a device is asked to prove. Every part is signed, so a proof made for one server or one
// action is worthless for another.
struct LoginChallenge {
    QByteArray action; // "join" or "sign-in"
    QString serverUrl;
    QByteArray nonce;
};

// One way to prove who you are. To add another, such as passkeys, derive a class, return it from
// loginMethodFor() and allow its name in the credentials table.
class LoginMethod {
public:
    virtual ~LoginMethod() = default;

    // Stored with the credential and sent by the app as "method".
    virtual QString name() const = 0;
    // Returns the key in the one form it is stored and compared in, or nothing if it is unusable.
    virtual QByteArray normalizedKey(const QByteArray& publicKey) const = 0;
    virtual bool verify(const QByteArray& publicKey, const LoginChallenge& challenge, const QByteArray& proof) const = 0;
};

// A P-256 key pair whose private half never leaves the device. The proof is an ECDSA signature.
class DeviceKeyLogin final : public LoginMethod {
public:
    QString name() const override;
    QByteArray normalizedKey(const QByteArray& publicKey) const override;
    bool verify(const QByteArray& publicKey, const LoginChallenge& challenge, const QByteArray& proof) const override;

    // The exact bytes the app signs.
    static QByteArray message(const LoginChallenge& challenge);
};

// Null when the name is unknown.
const LoginMethod* loginMethodFor(const QString& name);
