#pragma once

#include <QByteArray>
#include <QString>
#include <memory>

// The secret that proves this device is the one that joined. It never leaves the device: callers
// can ask for a signature, not for the key. Each platform stores it its own way in a subclass.
class DeviceKey {
public:
    virtual ~DeviceKey() = default;

    // The login method the server checks the signature with.
    virtual QString method() const { return QStringLiteral("device_key"); }
    virtual bool exists() const = 0;
    // Makes a key if there is none. An existing key is never replaced.
    virtual bool create() = 0;
    // P-256, as DER SubjectPublicKeyInfo. Empty when the key can't be used.
    virtual QByteArray publicKey() const = 0;
    // ECDSA with SHA-256, as DER. Empty when the key can't be used.
    virtual QByteArray sign(const QByteArray& message) const = 0;
    virtual void remove() = 0;
};

// Keeps the key in a file that only the current user can read. The file is not encrypted.
class FileDeviceKey final : public DeviceKey {
public:
    explicit FileDeviceKey(const QString& path);

    bool exists() const override;
    bool create() override;
    QByteArray publicKey() const override;
    QByteArray sign(const QByteArray& message) const override;
    void remove() override;

private:
    QString path_;
};

// The best storage this platform offers. The folder is private to the app.
std::unique_ptr<DeviceKey> platformDeviceKey(const QString& folder);
