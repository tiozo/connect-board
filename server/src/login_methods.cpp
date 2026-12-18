#include "login_methods.h"

#include <openssl/core_names.h>
#include <openssl/evp.h>
#include <openssl/x509.h>

#include <memory>

namespace {

using KeyPtr = std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)>;
using DigestPtr = std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)>;

// Reads a P-256 key in the standard SubjectPublicKeyInfo form, which Android also exports.
KeyPtr readKey(const QByteArray& der) {
    auto data = reinterpret_cast<const unsigned char*>(der.constData());
    const auto end = data + der.size();
    KeyPtr key(d2i_PUBKEY(nullptr, &data, der.size()), &EVP_PKEY_free);
    char group[32] = {};
    if (!key || data != end || !EVP_PKEY_is_a(key.get(), "EC")
        || EVP_PKEY_get_group_name(key.get(), group, sizeof(group), nullptr) != 1
        || qstrcmp(group, "prime256v1") != 0) {
        key.reset();
    }
    return key;
}

}

QString DeviceKeyLogin::name() const {
    return QStringLiteral("device_key");
}

QByteArray DeviceKeyLogin::normalizedKey(const QByteArray& publicKey) const {
    const KeyPtr key = readKey(publicKey);
    // One key can be written in several ways. Without this it could hold several accounts.
    if (!key
        || EVP_PKEY_set_utf8_string_param(
               key.get(), OSSL_PKEY_PARAM_EC_POINT_CONVERSION_FORMAT, OSSL_PKEY_EC_POINT_CONVERSION_FORMAT_UNCOMPRESSED) != 1) {
        return {};
    }
    unsigned char* encoded = nullptr;
    const int size = i2d_PUBKEY(key.get(), &encoded);
    if (size <= 0) {
        return {};
    }
    const QByteArray result(reinterpret_cast<const char*>(encoded), size);
    OPENSSL_free(encoded);
    return result;
}

bool DeviceKeyLogin::verify(const QByteArray& publicKey, const LoginChallenge& challenge, const QByteArray& proof) const {
    const KeyPtr key = readKey(publicKey);
    const DigestPtr context(EVP_MD_CTX_new(), &EVP_MD_CTX_free);
    const QByteArray signedBytes = message(challenge);
    return key && context
        && EVP_DigestVerifyInit(context.get(), nullptr, EVP_sha256(), nullptr, key.get()) == 1
        && EVP_DigestVerify(
               context.get(),
               reinterpret_cast<const unsigned char*>(proof.constData()), static_cast<size_t>(proof.size()),
               reinterpret_cast<const unsigned char*>(signedBytes.constData()), static_cast<size_t>(signedBytes.size())) == 1;
}

QByteArray DeviceKeyLogin::message(const LoginChallenge& challenge) {
    return QByteArrayLiteral("connect-board ") + challenge.action + '\n'
        + challenge.serverUrl.toUtf8() + '\n'
        + challenge.nonce.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
}

const LoginMethod* loginMethodFor(const QString& name) {
    static const DeviceKeyLogin deviceKey;
    static const LoginMethod* const methods[] = {&deviceKey};
    for (const LoginMethod* method : methods) {
        if (method->name() == name) {
            return method;
        }
    }
    return nullptr;
}
