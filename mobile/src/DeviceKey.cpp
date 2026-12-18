#include "DeviceKey.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>

#include <openssl/crypto.h>
#include <openssl/ec.h>
#include <openssl/evp.h>
#include <openssl/x509.h>

namespace {

using KeyPtr = std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)>;
using DigestPtr = std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)>;

KeyPtr readKey(const QString& path)
{
    KeyPtr key(nullptr, &EVP_PKEY_free);
    QFile file(path);
    if (file.open(QIODevice::ReadOnly)) {
        QByteArray der = file.readAll();
        auto data = reinterpret_cast<const unsigned char*>(der.constData());
        key.reset(d2i_AutoPrivateKey(nullptr, &data, der.size()));
        OPENSSL_cleanse(der.data(), der.size());
    }
    return key;
}

}

FileDeviceKey::FileDeviceKey(const QString& path)
    : path_(path) {}

bool FileDeviceKey::exists() const
{
    return QFile::exists(path_);
}

bool FileDeviceKey::create()
{
    if (exists()) {
        return !publicKey().isEmpty();
    }
    const KeyPtr key(EVP_EC_gen("P-256"), &EVP_PKEY_free);
    unsigned char* encoded = nullptr;
    const int size = key ? i2d_PrivateKey(key.get(), &encoded) : 0;
    if (size <= 0 || !QDir().mkpath(QFileInfo(path_).path())) {
        OPENSSL_free(encoded);
        return false;
    }
    // Written beside its final place first, so a crash can't leave half a key.
    const QString unfinished = path_ + QStringLiteral(".new");
    QFile::remove(unfinished);
    QFile file(unfinished);
    const bool written = file.open(QIODevice::WriteOnly | QIODevice::NewOnly, QFileDevice::ReadOwner | QFileDevice::WriteOwner)
        && file.write(reinterpret_cast<const char*>(encoded), size) == size
        && file.flush();
    file.close();
    OPENSSL_clear_free(encoded, size);
    if (!written || !QFile::rename(unfinished, path_)) {
        QFile::remove(unfinished);
        return false;
    }
    return true;
}

QByteArray FileDeviceKey::publicKey() const
{
    const KeyPtr key = readKey(path_);
    unsigned char* encoded = nullptr;
    const int size = key ? i2d_PUBKEY(key.get(), &encoded) : 0;
    const QByteArray result = size > 0 ? QByteArray(reinterpret_cast<const char*>(encoded), size) : QByteArray();
    OPENSSL_free(encoded);
    return result;
}

QByteArray FileDeviceKey::sign(const QByteArray& message) const
{
    const KeyPtr key = readKey(path_);
    const DigestPtr context(EVP_MD_CTX_new(), &EVP_MD_CTX_free);
    const auto data = reinterpret_cast<const unsigned char*>(message.constData());
    const auto length = static_cast<size_t>(message.size());
    size_t size = 0;
    if (!key || !context
        || EVP_DigestSignInit(context.get(), nullptr, EVP_sha256(), nullptr, key.get()) != 1
        || EVP_DigestSign(context.get(), nullptr, &size, data, length) != 1) {
        return {};
    }
    QByteArray signature(static_cast<qsizetype>(size), Qt::Uninitialized);
    if (EVP_DigestSign(context.get(), reinterpret_cast<unsigned char*>(signature.data()), &size, data, length) != 1) {
        return {};
    }
    signature.resize(static_cast<qsizetype>(size));
    return signature;
}

void FileDeviceKey::remove()
{
    QFile::remove(path_);
}

std::unique_ptr<DeviceKey> platformDeviceKey(const QString& folder)
{
    // The Android build will return a key held by the Android Keystore here.
    return std::make_unique<FileDeviceKey>(QDir(folder).filePath(QStringLiteral("device.key")));
}
