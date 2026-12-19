#include "api.h"
#include "cleanup.h"
#include "database.h"
#include "login.h"
#include "login_methods.h"
#include "media.h"
#include "relationships.h"
#include "welcome_page.h"

#include <QBuffer>
#include <QCryptographicHash>
#include <QColor>
#include <QDateTime>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QHostAddress>
#include <QImage>
#include <QImageReader>
#include <QImageWriter>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrl>
#include <QtTest/QtTest>

#include <openssl/core_names.h>
#include <openssl/ec.h>
#include <openssl/evp.h>
#include <openssl/x509.h>

#include <array>
#include <atomic>
#include <chrono>
#include <future>
#include <limits>
#include <memory>
#include <optional>
#include <thread>

namespace {

struct HttpResponse {
    int status = 0;
    QByteArray raw;
    QJsonObject json;
    QByteArray location;
    QByteArray idempotencyReplayed;
    QByteArray contentType;
    QByteArray cacheControl;
    QByteArray xContentTypeOptions;
};

struct TestUser {
    QByteArray token;
    QString id;
    QString displayName;
};

QByteArray base64Url(const QByteArray& data) {
    return data.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
}

constexpr auto kServerUrl = "https://board.test";

// Signs like a phone does.
class TestDevice {
public:
    explicit TestDevice(const char* curve = "P-256")
        : key_(EVP_EC_gen(curve), &EVP_PKEY_free) {}

    QByteArray publicKey(bool compressed = false) const {
        EVP_PKEY_set_utf8_string_param(
            key_.get(), OSSL_PKEY_PARAM_EC_POINT_CONVERSION_FORMAT,
            compressed ? OSSL_PKEY_EC_POINT_CONVERSION_FORMAT_COMPRESSED : OSSL_PKEY_EC_POINT_CONVERSION_FORMAT_UNCOMPRESSED);
        unsigned char* encoded = nullptr;
        const int size = i2d_PUBKEY(key_.get(), &encoded);
        const QByteArray result(reinterpret_cast<const char*>(encoded), size);
        OPENSSL_free(encoded);
        return result;
    }
    QByteArray sign(const QByteArray& message) const {
        const std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> context(EVP_MD_CTX_new(), &EVP_MD_CTX_free);
        size_t size = 0;
        const auto data = reinterpret_cast<const unsigned char*>(message.constData());
        EVP_DigestSignInit(context.get(), nullptr, EVP_sha256(), nullptr, key_.get());
        EVP_DigestSign(context.get(), nullptr, &size, data, message.size());
        QByteArray signature(static_cast<int>(size), Qt::Uninitialized);
        EVP_DigestSign(context.get(), reinterpret_cast<unsigned char*>(signature.data()), &size, data, message.size());
        signature.resize(static_cast<int>(size));
        return signature;
    }

private:
    std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)> key_;
};

QByteArray multipartBody(const QByteArray& boundary, const QList<QPair<QString, QString>>& fields) {
    QByteArray body;
    for (const auto& field : fields) {
        body += QByteArrayLiteral("--") + boundary + QByteArrayLiteral("\r\n");
        body += QByteArrayLiteral("Content-Disposition: form-data; name=\"") + field.first.toUtf8() + QByteArrayLiteral("\"\r\n\r\n");
        body += field.second.toUtf8() + QByteArrayLiteral("\r\n");
    }
    body += QByteArrayLiteral("--") + boundary + QByteArrayLiteral("--\r\n");
    return body;
}

QString uuidForIndex(int index) {
    return QStringLiteral("10000000-0000-4000-8000-%1").arg(index, 12, 10, QLatin1Char('0'));
}

quint32 crc32(const QByteArray& data) {
    quint32 crc = 0xffffffffu;
    for (const char byte : data) {
        crc ^= static_cast<unsigned char>(byte);
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc & 1u) ? (crc >> 1) ^ 0xedb88320u : (crc >> 1);
        }
    }
    return crc ^ 0xffffffffu;
}

QByteArray makeImageBytes(const QByteArray& format, int width, int height, const QColor& color, bool location = false) {
    QImage image(width, height, QImage::Format_RGB32);
    image.fill(color);
    QBuffer buffer;
    if (!buffer.open(QIODevice::WriteOnly)) {
        return {};
    }
    QImageWriter writer(&buffer, format);
    if (location) writer.setText(QStringLiteral("Location"), QStringLiteral("SyntheticLocationMarker"));
    if (!writer.write(image)) {
        return {};
    }
    return buffer.data();
}

QByteArray makeOversizedPngHeader(int width, int height) {
    QByteArray png = makeImageBytes(QByteArrayLiteral("png"), 1, 1, Qt::red);
    if (png.size() < 33 || png.mid(12, 4) != QByteArrayLiteral("IHDR")) {
        return {};
    }
    png[16] = static_cast<char>((width >> 24) & 0xff);
    png[17] = static_cast<char>((width >> 16) & 0xff);
    png[18] = static_cast<char>((width >> 8) & 0xff);
    png[19] = static_cast<char>(width & 0xff);
    png[20] = static_cast<char>((height >> 24) & 0xff);
    png[21] = static_cast<char>((height >> 16) & 0xff);
    png[22] = static_cast<char>((height >> 8) & 0xff);
    png[23] = static_cast<char>(height & 0xff);
    const quint32 checksum = crc32(png.mid(12, 17));
    png[29] = static_cast<char>((checksum >> 24) & 0xff);
    png[30] = static_cast<char>((checksum >> 16) & 0xff);
    png[31] = static_cast<char>((checksum >> 8) & 0xff);
    png[32] = static_cast<char>(checksum & 0xff);
    return png;
}

QByteArray makeGifBytes(bool secondFrame, bool comment) {
    QByteArray gif = QByteArray::fromHex("47494638396101000100800000000000ffffff");
    gif += QByteArray::fromHex("21FF0B4E45545343415045322E300301000000");
    if (comment) {
        gif += QByteArray::fromHex("21FE0568656C6C6F00");
    }
    gif += QByteArray::fromHex("21F904000A000000");
    gif += QByteArray::fromHex("2C000000000100010000");
    gif += QByteArray::fromHex("0202440100");
    if (secondFrame) {
        gif += QByteArray::fromHex("21F9040014000000");
        gif += QByteArray::fromHex("2C000000000100010000");
        gif += QByteArray::fromHex("02024C0100");
    }
    gif += QByteArray::fromHex("3B");
    return gif;
}

}

class IdentityRelationshipTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase();
    void cleanupTestCase();
    void joinWithDeviceKey();
    void signInNeedsTheRightProof_data();
    void signInNeedsTheRightProof();
    void invitationJoinsOnlyOnePerson();
    void sessionsEnd();
    void unusedAccountsAreDeleted();
    void finishedInvitationsAreDeleted();
    void healthTellsWhenSomethingIsWrong();
    void welcomePageOpens();
    void requestLimitsCount();
    void requestLimitsOverHttp();
    void oversizedRequestsAreRefusedEarly();
    void clientAddress_data();
    void clientAddress();
    void serverAddress_data();
    void serverAddress();
    void invitationExpiryAndCancellation();
    void invitationAcceptanceAndSelfInvite();
    void friendshipAndBlocks();
    void removalDuringSend();
    void noteDeliveryAndRetry();
    void wallQueriesAndPagination();
    void mediaProcessingAndStorage();
    void locationMetadata_data();
    void locationMetadata();
    void deletionAndCleanup();
    void postsAreDeletedAfterOneDay();
    void cleanupContinuesPastStuckFiles();
    void picturesAreStoredSmaller();
    void sendingLimits();
    void privacyMatrix_data();
    void privacyMatrix();

private:
    QJsonObject challenge();
    // The body of a join or sign-in request. Tests change single fields to break it.
    QJsonObject proof(
        const TestDevice& device,
        const QByteArray& action,
        const QString& serverUrl = QString::fromLatin1(kServerUrl));
    HttpResponse join(const TestDevice& device, const QString& code, const QString& name);
    HttpResponse signIn(const TestDevice& device);
    QString serverInvitation();
    HttpResponse request(
        const QByteArray& method,
        const QString& path,
        const QByteArray& token = {},
        const QByteArray& body = {});
    HttpResponse requestRaw(
        const QByteArray& method,
        const QString& path,
        const QByteArray& token,
        const QByteArray& body,
        const QList<QPair<QByteArray, QByteArray>>& headers);
    QNetworkReply* startRequestRaw(
        const QByteArray& method,
        const QString& path,
        const QByteArray& token,
        const QByteArray& body,
        const QList<QPair<QByteArray, QByteArray>>& headers);
    HttpResponse finishReply(QNetworkReply* reply);
    HttpResponse requestJson(
        const QByteArray& method,
        const QString& path,
        const QByteArray& token,
        const QJsonObject& body);
    HttpResponse sendNote(
        const QByteArray& token,
        const QByteArray& idempotencyKey,
        const QString& recipientId,
        const QString& note,
        bool includeNote = true,
        bool includeKey = true);
    QNetworkReply* startSendMedia(
        const QByteArray& token,
        const QByteArray& idempotencyKey,
        const QString& recipientId,
        const QString& note,
        bool includeNote,
        const QByteArray& attachment,
        const QByteArray& attachmentContentType);
    HttpResponse sendMedia(
        const QByteArray& token,
        const QByteArray& idempotencyKey,
        const QString& recipientId,
        const QString& note,
        bool includeNote,
        const QByteArray& attachment,
        const QByteArray& attachmentContentType);
    std::optional<TestUser> bootstrapUser(const QString& label, const QString& name);
    QString createInvitationCode(const QByteArray& token, QString* invitationId = nullptr);
    bool makeFriends(const TestUser& inviter, const TestUser& acceptor);

    QString databaseUrl_;
    std::unique_ptr<Api> api_;
    std::unique_ptr<QHttpServer> server_;
    std::unique_ptr<QNetworkAccessManager> network_;
    QTemporaryDir mediaDir_;
    quint16 port_ = 0;
};

void IdentityRelationshipTests::initTestCase() {
    databaseUrl_ = qEnvironmentVariable(
        "CB_DATABASE_URL",
        QStringLiteral("postgresql://postgres:test@postgres:5432/connect_board_test"));

    QString dbError;
    PgConnection connection = PgConnection::open(databaseUrl_, &dbError);
    QVERIFY2(connection.isOpen(), qPrintable(dbError));
    PgResult schema = connection.execParams(
        QByteArrayLiteral("SELECT 1 FROM pg_class c JOIN pg_namespace n ON n.oid = c.relnamespace WHERE n.nspname = 'public' AND c.relname = 'accounts' AND c.relkind = 'r'"));
    QVERIFY(schema.ok());
    QCOMPARE(schema.rows(), 1);

    QVERIFY(mediaDir_.isValid());
    api_ = std::make_unique<Api>(
        databaseUrl_,
        QString::fromLatin1(kServerUrl),
        QByteArrayLiteral("server-test-cursor-secret-0123456789"),
        mediaDir_.path());
    QString validationError;
    QVERIFY2(api_->validate(&validationError), qPrintable(validationError));

    server_ = std::make_unique<QHttpServer>();
    QVERIFY(api_->registerRoutes(*server_));
    auto* tcpServer = new QTcpServer();
    QVERIFY(tcpServer->listen(QHostAddress::LocalHost, 0));
    QVERIFY(server_->bind(tcpServer));
    port_ = tcpServer->serverPort();
    QVERIFY2(port_ != 0, "Server failed to listen");
    network_ = std::make_unique<QNetworkAccessManager>();
}

void IdentityRelationshipTests::cleanupTestCase() {
    network_.reset();
    server_.reset();
    api_.reset();
}

QJsonObject IdentityRelationshipTests::challenge() {
    return request(QByteArrayLiteral("POST"), QStringLiteral("/v1/auth/challenges")).json;
}

QJsonObject IdentityRelationshipTests::proof(const TestDevice& device, const QByteArray& action, const QString& serverUrl) {
    const QJsonObject issued = challenge();
    const QByteArray nonce = QByteArray::fromBase64(
        issued.value(QStringLiteral("nonce")).toString().toLatin1(), QByteArray::Base64UrlEncoding);
    return {
        {QStringLiteral("method"), QStringLiteral("device_key")},
        {QStringLiteral("challengeId"), issued.value(QStringLiteral("id"))},
        {QStringLiteral("publicKey"), QString::fromLatin1(base64Url(device.publicKey()))},
        {QStringLiteral("proof"), QString::fromLatin1(base64Url(device.sign(DeviceKeyLogin::message({action, serverUrl, nonce}))))}};
}

HttpResponse IdentityRelationshipTests::join(const TestDevice& device, const QString& code, const QString& name) {
    QJsonObject body = proof(device, QByteArrayLiteral("join"));
    body.insert(QStringLiteral("inviteCode"), code);
    body.insert(QStringLiteral("displayName"), name);
    return requestJson(QByteArrayLiteral("POST"), QStringLiteral("/v1/auth/join"), {}, body);
}

HttpResponse IdentityRelationshipTests::signIn(const TestDevice& device) {
    return requestJson(
        QByteArrayLiteral("POST"), QStringLiteral("/v1/auth/sign-in"), {}, proof(device, QByteArrayLiteral("sign-in")));
}

QString IdentityRelationshipTests::serverInvitation() {
    PgConnection connection = PgConnection::open(databaseUrl_);
    return createServerInvitation(connection);
}

HttpResponse IdentityRelationshipTests::request(
    const QByteArray& method,
    const QString& path,
    const QByteArray& token,
    const QByteArray& body) {
    QList<QPair<QByteArray, QByteArray>> headers;
    if (method == QByteArrayLiteral("POST")) {
        headers.append({QByteArrayLiteral("Content-Type"), QByteArrayLiteral("application/json")});
    }
    return requestRaw(method, path, token, body, headers);
}

QNetworkReply* IdentityRelationshipTests::startRequestRaw(
    const QByteArray& method,
    const QString& path,
    const QByteArray& token,
    const QByteArray& body,
    const QList<QPair<QByteArray, QByteArray>>& headers) {
    QNetworkRequest networkRequest(QUrl(QStringLiteral("http://127.0.0.1:%1%2").arg(port_).arg(path)));
    if (!token.isEmpty()) {
        networkRequest.setRawHeader(QByteArrayLiteral("Authorization"), QByteArrayLiteral("Bearer ") + token);
    }
    for (const auto& header : headers) {
        networkRequest.setRawHeader(header.first, header.second);
    }

    if (method == QByteArrayLiteral("GET")) {
        return network_->get(networkRequest);
    }
    if (method == QByteArrayLiteral("DELETE")) {
        return network_->deleteResource(networkRequest);
    }
    if (method == QByteArrayLiteral("POST")) {
        return network_->post(networkRequest, body);
    }
    return network_->sendCustomRequest(networkRequest, method, body);
}

HttpResponse IdentityRelationshipTests::finishReply(QNetworkReply* reply) {
    if (!reply->isFinished()) {
        QEventLoop loop;
        QTimer timer;
        timer.setSingleShot(true);
        QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
        QObject::connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
        timer.start(15000);
        loop.exec();
    }

    HttpResponse response;
    if (!reply->isFinished()) {
        reply->abort();
        response.status = -1;
    } else {
        const QVariant statusAttribute = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute);
        response.status = statusAttribute.isValid() ? statusAttribute.toInt() : 0;
        response.raw = reply->readAll();
        response.location = reply->rawHeader(QByteArrayLiteral("Location"));
        response.idempotencyReplayed = reply->rawHeader(QByteArrayLiteral("Idempotency-Replayed"));
        response.contentType = reply->rawHeader(QByteArrayLiteral("Content-Type"));
        response.cacheControl = reply->rawHeader(QByteArrayLiteral("Cache-Control"));
        response.xContentTypeOptions = reply->rawHeader(QByteArrayLiteral("X-Content-Type-Options"));
        QJsonParseError error;
        const QJsonDocument document = QJsonDocument::fromJson(response.raw, &error);
        if (error.error == QJsonParseError::NoError && document.isObject()) {
            response.json = document.object();
        }
    }
    reply->deleteLater();
    return response;
}

HttpResponse IdentityRelationshipTests::requestRaw(
    const QByteArray& method,
    const QString& path,
    const QByteArray& token,
    const QByteArray& body,
    const QList<QPair<QByteArray, QByteArray>>& headers) {
    return finishReply(startRequestRaw(method, path, token, body, headers));
}

HttpResponse IdentityRelationshipTests::sendNote(
    const QByteArray& token,
    const QByteArray& idempotencyKey,
    const QString& recipientId,
    const QString& note,
    bool includeNote,
    bool includeKey) {
    const QByteArray boundary = QByteArrayLiteral("----ConnectBoardBoundary7MA4YWxkTrZu0gW");
    QList<QPair<QString, QString>> fields;
    fields.append({QStringLiteral("recipientId"), recipientId});
    if (includeNote) {
        fields.append({QStringLiteral("note"), note});
    }
    const QByteArray body = multipartBody(boundary, fields);
    QList<QPair<QByteArray, QByteArray>> headers;
    headers.append({QByteArrayLiteral("Content-Type"), QByteArrayLiteral("multipart/form-data; boundary=") + boundary});
    if (includeKey) {
        headers.append({QByteArrayLiteral("Idempotency-Key"), idempotencyKey});
    }
    return requestRaw(QByteArrayLiteral("POST"), QStringLiteral("/v1/posts"), token, body, headers);
}

QNetworkReply* IdentityRelationshipTests::startSendMedia(
    const QByteArray& token,
    const QByteArray& idempotencyKey,
    const QString& recipientId,
    const QString& note,
    bool includeNote,
    const QByteArray& attachment,
    const QByteArray& attachmentContentType) {
    const QByteArray boundary = QByteArrayLiteral("----ConnectBoardBoundaryMedia7MA4YWxkTrZu0gW");
    QByteArray body;
    body += QByteArrayLiteral("--") + boundary + QByteArrayLiteral("\r\n");
    body += QByteArrayLiteral("Content-Disposition: form-data; name=\"recipientId\"\r\n\r\n");
    body += recipientId.toUtf8() + QByteArrayLiteral("\r\n");
    if (includeNote) {
        body += QByteArrayLiteral("--") + boundary + QByteArrayLiteral("\r\n");
        body += QByteArrayLiteral("Content-Disposition: form-data; name=\"note\"\r\n\r\n");
        body += note.toUtf8() + QByteArrayLiteral("\r\n");
    }
    body += QByteArrayLiteral("--") + boundary + QByteArrayLiteral("\r\n");
    body += QByteArrayLiteral("Content-Disposition: form-data; name=\"attachment\"; filename=\"upload.bin\"\r\n");
    body += QByteArrayLiteral("Content-Type: ") + attachmentContentType + QByteArrayLiteral("\r\n\r\n");
    body += attachment + QByteArrayLiteral("\r\n");
    body += QByteArrayLiteral("--") + boundary + QByteArrayLiteral("--\r\n");

    QList<QPair<QByteArray, QByteArray>> headers;
    headers.append({QByteArrayLiteral("Content-Type"), QByteArrayLiteral("multipart/form-data; boundary=") + boundary});
    headers.append({QByteArrayLiteral("Idempotency-Key"), idempotencyKey});
    return startRequestRaw(QByteArrayLiteral("POST"), QStringLiteral("/v1/posts"), token, body, headers);
}

HttpResponse IdentityRelationshipTests::sendMedia(
    const QByteArray& token,
    const QByteArray& idempotencyKey,
    const QString& recipientId,
    const QString& note,
    bool includeNote,
    const QByteArray& attachment,
    const QByteArray& attachmentContentType) {
    return finishReply(startSendMedia(token, idempotencyKey, recipientId, note, includeNote, attachment, attachmentContentType));
}

HttpResponse IdentityRelationshipTests::requestJson(
    const QByteArray& method,
    const QString& path,
    const QByteArray& token,
    const QJsonObject& body) {
    return request(method, path, token, QJsonDocument(body).toJson(QJsonDocument::Compact));
}

std::optional<TestUser> IdentityRelationshipTests::bootstrapUser(const QString& label, const QString& name) {
    const HttpResponse response = join(TestDevice(), serverInvitation(), name);
    if (response.status != 201) {
        qWarning("%s could not join: %d %s", qPrintable(label), response.status, response.raw.constData());
        return std::nullopt;
    }
    const QJsonObject account = response.json.value(QStringLiteral("account")).toObject();
    return TestUser{
        response.json.value(QStringLiteral("token")).toString().toLatin1(),
        account.value(QStringLiteral("id")).toString(),
        account.value(QStringLiteral("displayName")).toString()};
}

QString IdentityRelationshipTests::createInvitationCode(const QByteArray& token, QString* invitationId) {
    const HttpResponse response = request(QByteArrayLiteral("POST"), QStringLiteral("/v1/invitations"), token);
    if (response.status != 201) {
        return {};
    }
    if (invitationId) {
        *invitationId = response.json.value(QStringLiteral("id")).toString();
    }
    return response.json.value(QStringLiteral("code")).toString();
}

bool IdentityRelationshipTests::makeFriends(const TestUser& inviter, const TestUser& acceptor) {
    const QString code = createInvitationCode(inviter.token);
    if (code.isEmpty()) {
        return false;
    }
    const HttpResponse response = requestJson(
        QByteArrayLiteral("POST"),
        QStringLiteral("/v1/invitations/accept"),
        acceptor.token,
        QJsonObject{{QStringLiteral("code"), code}});
    return response.status == 201;
}

void IdentityRelationshipTests::joinWithDeviceKey() {
    const TestDevice aliceDevice;
    const HttpResponse alice = join(aliceDevice, serverInvitation(), QStringLiteral("  Ånh 🌸 "));
    QCOMPARE(alice.status, 201);
    QCOMPARE(alice.cacheControl, QByteArrayLiteral("no-store"));
    const QByteArray token = alice.json.value("token").toString().toLatin1();
    QCOMPARE(alice.json.value("account").toObject().value("displayName").toString(), QStringLiteral("Ånh 🌸"));

    const HttpResponse me = request("GET", "/v1/me", token);
    QCOMPARE(me.status, 200);
    QCOMPARE(me.json, alice.json.value("account").toObject());
    QCOMPARE(me.json.keys(), QStringList({"createdAt", "displayName", "id"}));
    // A code made on the server adds no friend; a friend's code does.
    QVERIFY(request("GET", "/v1/friends", token).json.value("items").toArray().isEmpty());
    const TestDevice bobDevice;
    const QString code = createInvitationCode(token);
    const HttpResponse bob = join(bobDevice, code, QStringLiteral("Bob"));
    QCOMPARE(bob.status, 201);
    const QJsonArray friends = request("GET", "/v1/friends", token).json.value("items").toArray();
    QCOMPARE(friends.size(), 1);
    QCOMPARE(friends.first().toObject().value("friend").toObject().value("displayName").toString(), QStringLiteral("Bob"));

    // Joining twice, as after a lost answer, signs in to the same account. So does the same key
    // written another way.
    const HttpResponse again = join(bobDevice, code, QStringLiteral("Someone else"));
    QCOMPARE(again.status, 200);
    QCOMPARE(again.json.value("account"), bob.json.value("account"));
    QJsonObject compressed = proof(bobDevice, "sign-in");
    compressed.insert("publicKey", QString::fromLatin1(base64Url(bobDevice.publicKey(true))));
    QCOMPARE(requestJson("POST", "/v1/auth/sign-in", {}, compressed).json.value("account"), bob.json.value("account"));

    // The server stores the key and a hash of the token, never the token.
    QString error;
    PgConnection connection = PgConnection::open(databaseUrl_, &error);
    QVERIFY2(connection.isOpen(), qPrintable(error));
    const QByteArray id = me.json.value("id").toString().toLatin1();
    PgResult stored = connection.execParams(
        "SELECT encode(c.public_key, 'hex'), encode(s.token_hash, 'hex') FROM credentials c JOIN sessions s USING (account_id) WHERE account_id = $1::uuid", {id});
    QVERIFY(stored.ok() && stored.rows() == 1);
    QCOMPARE(stored.value(0, 0).toLatin1(), aliceDevice.publicKey().toHex());
    QCOMPARE(stored.value(0, 1).toLatin1(), QCryptographicHash::hash(token, QCryptographicHash::Sha256).toHex());

    const QString unused = serverInvitation();
    for (const QString& name : {QString(), QStringLiteral("   "), QString(41, 'x'), QStringLiteral("Two\nlines")}) {
        QCOMPARE(join(TestDevice(), unused, name).status, 400);
    }
    QCOMPARE(join(TestDevice(), "UNKNOWN-CODE", "Eve").status, 410);
    QCOMPARE(join(TestDevice(), unused, QString(40, 'x')).status, 201);
    // Accepting a server code while already signed in would do nothing, so it is refused.
    QCOMPARE(requestJson("POST", "/v1/invitations/accept", token, {{"code", serverInvitation()}}).status, 410);
}

void IdentityRelationshipTests::signInNeedsTheRightProof_data() {
    QTest::addColumn<QString>("change");
    QTest::addColumn<int>("status");
    QTest::newRow("unchanged") << "" << 200;
    QTest::newRow("another device signed it") << "other-key" << 401;
    QTest::newRow("signed for another server") << "other-server" << 401;
    QTest::newRow("signed for joining") << "other-action" << 401;
    QTest::newRow("signed another challenge") << "other-challenge" << 401;
    QTest::newRow("challenge used before") << "used" << 401;
    QTest::newRow("challenge expired") << "expired" << 401;
    QTest::newRow("altered signature") << "altered" << 401;
    QTest::newRow("another kind of key") << "other-curve" << 401;
    QTest::newRow("device never joined") << "stranger" << 401;
    QTest::newRow("unknown method") << "method" << 400;
    QTest::newRow("key is not base64") << "encoding" << 400;
    QTest::newRow("extra field") << "extra" << 400;
}

void IdentityRelationshipTests::signInNeedsTheRightProof() {
    QFETCH(QString, change);
    QFETCH(int, status);
    const TestDevice device;
    const TestDevice other(change == "other-curve" ? "P-384" : "P-256");
    const HttpResponse joined = join(device, serverInvitation(), "Proof");
    QCOMPARE(joined.status, 201);

    QJsonObject body = proof(device, change == "other-action" ? "join" : "sign-in",
        change == "other-server" ? QStringLiteral("https://evil.test") : QString::fromLatin1(kServerUrl));
    if (change == "other-key") {
        body.insert("proof", proof(other, "sign-in").value("proof"));
    } else if (change == "other-challenge") {
        body.insert("challengeId", challenge().value("id"));
    } else if (change == "used") {
        // Even a failed attempt uses up the challenge.
        QJsonObject wrong = body;
        wrong.insert("publicKey", QString::fromLatin1(base64Url(other.publicKey())));
        QCOMPARE(requestJson("POST", "/v1/auth/sign-in", {}, wrong).status, 401);
    } else if (change == "expired") {
        PgConnection connection = PgConnection::open(databaseUrl_);
        QVERIFY(connection.execParams("UPDATE login_challenges SET expires_at = now() WHERE id = $1::uuid",
            {body.value("challengeId").toString().toLatin1()}).ok());
    } else if (change == "altered") {
        QByteArray signature = QByteArray::fromBase64(body.value("proof").toString().toLatin1(), QByteArray::Base64UrlEncoding);
        signature.back() = static_cast<char>(signature.back() ^ 1);
        body.insert("proof", QString::fromLatin1(base64Url(signature)));
    } else if (change == "other-curve" || change == "stranger") {
        body = proof(other, "sign-in");
    } else if (change == "method") {
        body.insert("method", "password");
    } else if (change == "encoding") {
        body.insert("publicKey", "not base64!");
    } else if (change == "extra") {
        body.insert("accountId", joined.json.value("account").toObject().value("id"));
    }
    const HttpResponse response = requestJson("POST", "/v1/auth/sign-in", {}, body);
    QCOMPARE(response.status, status);
    QCOMPARE(response.json.contains("token"), status == 200);
    if (change == "stranger") {
        QCOMPARE(response.json.value("code").toString(), QStringLiteral("not_joined"));
    }
}

void IdentityRelationshipTests::invitationJoinsOnlyOnePerson() {
    const auto alice = bootstrapUser(QStringLiteral("one-alice"), QStringLiteral("Alice"));
    QVERIFY(alice);
    const QString code = createInvitationCode(alice->token);
    PgConnection connection = PgConnection::open(databaseUrl_);
    const auto accounts = [&]() { return connection.execParams("SELECT count(*) FROM accounts").value(0, 0).toInt(); };
    const int before = accounts();

    QList<QNetworkReply*> replies;
    const std::array<TestDevice, 4> devices;
    for (const TestDevice& device : devices) {
        QJsonObject body = proof(device, "join");
        body.insert("inviteCode", code);
        body.insert("displayName", "Racer");
        replies.append(startRequestRaw("POST", "/v1/auth/join", {}, QJsonDocument(body).toJson(), {{"Content-Type", "application/json"}}));
    }
    int joined = 0;
    for (QNetworkReply* reply : replies) {
        const int status = finishReply(reply).status;
        QVERIFY(status == 201 || status == 410);
        joined += status == 201;
    }
    QCOMPARE(joined, 1);
    // The others left no account behind.
    QCOMPARE(accounts(), before + 1);
    QCOMPARE(request("GET", "/v1/friends", alice->token).json.value("items").toArray().size(), 1);
}

void IdentityRelationshipTests::sessionsEnd() {
    const TestDevice device;
    const HttpResponse joined = join(device, serverInvitation(), "Session");
    QCOMPARE(joined.status, 201);
    const QByteArray first = joined.json.value("token").toString().toLatin1();
    const QByteArray second = signIn(device).json.value("token").toString().toLatin1();
    const QByteArray third = signIn(device).json.value("token").toString().toLatin1();
    QVERIFY(first != second && !third.isEmpty());

    QCOMPARE(request("GET", "/v1/me").status, 401);
    QCOMPARE(requestRaw("GET", "/v1/me", {}, {}, {{"Authorization", "Basic " + first}}).status, 401);
    QCOMPARE(request("GET", "/v1/me", first + 'x').status, 401);

    QCOMPARE(request("POST", "/v1/auth/sign-out", first).status, 204);
    QCOMPARE(request("GET", "/v1/me", first).status, 401);
    QCOMPARE(request("GET", "/v1/me", second).status, 200);

    PgConnection connection = PgConnection::open(databaseUrl_);
    QVERIFY(connection.execParams("UPDATE sessions SET expires_at = now() WHERE token_hash = sha256($1::bytea)", {second}).ok());
    QCOMPARE(request("GET", "/v1/me", second).status, 401);
    QVERIFY(challenge().contains("id"));
    QVERIFY(connection.exec("UPDATE login_challenges SET expires_at = now()").ok());
    CleanupSummary summary;
    QVERIFY(runCleanup(connection, MediaStorage(mediaDir_.path()), &summary));
    const QByteArray id = joined.json.value("account").toObject().value("id").toString().toLatin1();
    QCOMPARE(connection.execParams("SELECT count(*) FROM sessions WHERE account_id = $1::uuid", {id}).value(0, 0), QStringLiteral("1"));
    QCOMPARE(connection.exec("SELECT count(*) FROM login_challenges").value(0, 0), QStringLiteral("0"));

    // Deleting the account forgets the nickname and key. The device may join again as someone new.
    QCOMPARE(request("DELETE", "/v1/me", third).status, 204);
    QCOMPARE(request("GET", "/v1/me", third).status, 401);
    QCOMPARE(signIn(device).json.value("code").toString(), QStringLiteral("not_joined"));
    PgResult left = connection.execParams(
        "SELECT display_name, (SELECT count(*) FROM credentials WHERE account_id = a.id), (SELECT count(*) FROM sessions WHERE account_id = a.id) FROM accounts a WHERE id = $1::uuid", {id});
    QCOMPARE(left.value(0, 0), QStringLiteral("Deleted account"));
    QCOMPARE(left.value(0, 1), QStringLiteral("0"));
    QCOMPARE(left.value(0, 2), QStringLiteral("0"));
    const HttpResponse rejoined = join(device, serverInvitation(), "New start");
    QCOMPARE(rejoined.status, 201);
    QVERIFY(rejoined.json.value("account").toObject().value("id").toString().toLatin1() != id);
}

void IdentityRelationshipTests::unusedAccountsAreDeleted() {
    const TestDevice returning;
    const HttpResponse returned = join(returning, serverInvitation(), "Returning");
    const auto lost = bootstrapUser(QStringLiteral("unused-lost"), QStringLiteral("Lost phone"));
    const auto friendOfLost = bootstrapUser(QStringLiteral("unused-friend"), QStringLiteral("Friend"));
    QVERIFY(returned.status == 201 && lost && friendOfLost && makeFriends(*lost, *friendOfLost));
    QCOMPARE(sendMedia(lost->token, uuidForIndex(1).toLatin1(), friendOfLost->id, {}, false, makeImageBytes("png", 8, 6, Qt::blue), "image/png").status, 201);

    PgConnection connection = PgConnection::open(databaseUrl_);
    const QByteArray returningId = returned.json.value("account").toObject().value("id").toString().toLatin1();
    const auto unusedFor = [&](const QByteArray& id, const QByteArray& age) {
        return connection.execParams("UPDATE accounts SET created_at = now() - interval '1 year', last_used_at = now() - $2::interval WHERE id = $1::uuid", {id, age}).ok();
    };
    QVERIFY(unusedFor(lost->id.toLatin1(), "90 days") && unusedFor(returningId, "91 days"));
    QVERIFY(unusedFor(friendOfLost->id.toLatin1(), "89 days 23 hours"));
    QCOMPARE(signIn(returning).status, 200);

    CleanupSummary summary;
    QVERIFY(runCleanup(connection, MediaStorage(mediaDir_.path()), &summary));
    QCOMPARE(summary.accountsRemoved, 1);
    QCOMPARE(summary.jobsCompleted, 1);
    QCOMPARE(request("GET", "/v1/me", lost->token).status, 401);
    QCOMPARE(request("GET", "/v1/me", friendOfLost->token).status, 200);
    QVERIFY(request("GET", "/v1/friends", friendOfLost->token).json.value("items").toArray().isEmpty());
    QCOMPARE(signIn(returning).status, 200);
}

void IdentityRelationshipTests::finishedInvitationsAreDeleted() {
    const auto inviter = bootstrapUser(QStringLiteral("finished-inviter"), QStringLiteral("Inviter"));
    const auto friendOfInviter = bootstrapUser(QStringLiteral("finished-friend"), QStringLiteral("Friend"));
    QVERIFY(inviter && friendOfInviter && makeFriends(*inviter, *friendOfInviter));
    QString canceledId;
    QVERIFY(!createInvitationCode(inviter->token, &canceledId).isEmpty());
    QCOMPARE(request("DELETE", "/v1/invitations/" + canceledId, inviter->token).status, 204);
    const QString open = createInvitationCode(inviter->token);

    PgConnection connection = PgConnection::open(databaseUrl_);
    QVERIFY(connection.execParams("INSERT INTO invitations (code, inviter_id, created_at, expires_at) "
        "VALUES ('finished-expired', $1::uuid, now() - interval '24 hours', now())", {inviter->id.toLatin1()}).ok());
    CleanupSummary summary;
    QVERIFY(runCleanup(connection, MediaStorage(mediaDir_.path()), &summary));
    PgResult left = connection.execParams("SELECT code FROM invitations WHERE inviter_id = $1::uuid", {inviter->id.toLatin1()});
    QCOMPARE(left.rows(), 1);
    QCOMPARE(left.value(0, 0), open);
    QCOMPARE(request("GET", "/v1/friends", inviter->token).json.value("items").toArray().size(), 1);
}

void IdentityRelationshipTests::healthTellsWhenSomethingIsWrong() {
    const HttpResponse healthy = request("GET", "/health");
    QCOMPARE(healthy.status, 200);
    QCOMPARE(healthy.raw, QByteArrayLiteral("ok"));

    PgConnection connection = PgConnection::open(databaseUrl_);
    QVERIFY(DiskHasSpace(mediaDir_.path(), 1).passes(connection));
    QVERIFY(!DiskHasSpace(mediaDir_.path(), std::numeric_limits<qint64>::max()).passes(connection));
    QVERIFY(!DiskHasSpace(QStringLiteral("/missing"), 1).passes(connection));
    QVERIFY(!isHealthy(QStringLiteral("postgresql://nobody@127.0.0.1:1/none"), {}));

    const auto sender = bootstrapUser(QStringLiteral("health-sender"), QStringLiteral("Sender"));
    const auto recipient = bootstrapUser(QStringLiteral("health-recipient"), QStringLiteral("Recipient"));
    QVERIFY(sender && recipient && makeFriends(*sender, *recipient));
    QCOMPARE(sendNote(sender->token, uuidForIndex(1).toLatin1(), recipient->id, QStringLiteral("Late")).status, 201);
    QVERIFY(connection.execParams("UPDATE posts SET created_at = now() - interval '26 hours' WHERE sender_id = $1::uuid", {sender->id.toLatin1()}).ok());
    const HttpResponse late = request("GET", "/health");
    QCOMPARE(late.status, 503);
    QCOMPARE(late.raw, QByteArrayLiteral("not ok"));
    CleanupSummary summary;
    QVERIFY(runCleanup(connection, MediaStorage(mediaDir_.path()), &summary));
    QCOMPARE(request("GET", "/health").status, 200);
}

void IdentityRelationshipTests::welcomePageOpens() {
    QCOMPARE(inviteLink("https://board.test", "CB-1"), QStringLiteral("https://board.test/join#CB-1"));
    QNetworkReply* reply = startRequestRaw("GET", "/join", {}, {}, {});
    QSignalSpy finished(reply, &QNetworkReply::finished);
    QVERIFY(finished.wait());
    const QByteArray policy = reply->rawHeader("Content-Security-Policy");
    const HttpResponse page = finishReply(reply);
    QCOMPARE(page.status, 200);
    QVERIFY(page.contentType.startsWith("text/html"));
    QCOMPARE(page.xContentTypeOptions, QByteArrayLiteral("nosniff"));
    // The browser runs the page's own script and nothing else.
    const qsizetype start = page.raw.indexOf("<script>") + 8;
    const QByteArray script = page.raw.mid(start, page.raw.indexOf("</script>") - start);
    QVERIFY(policy.contains("script-src 'sha256-" + QCryptographicHash::hash(script, QCryptographicHash::Sha256).toBase64() + "'"));
    QVERIFY(policy.contains("default-src 'none'") && !policy.contains("unsafe"));
}

void IdentityRelationshipTests::requestLimitsCount() {
    using namespace std::chrono_literals;
    const auto start = RequestLimit::Clock::now();
    const RequestInfo join{"POST", "/v1/auth/join", "203.0.113.1", {}};
    RequestInfo neighbour = join;
    neighbour.address = "203.0.113.2";
    RequestInfo reading{"", "/v1/me", "203.0.113.1", {}};

    JoinLimit limit(3);
    for (int attempt = 0; attempt < 3; ++attempt) {
        QVERIFY(!limit.check(join, start + attempt * 1min));
    }
    const auto hit = limit.check(join, start + 10min);
    QVERIFY(hit);
    QCOMPARE(hit->retryAfterSeconds, 50 * 60);
    // Others, and other requests, are unaffected. Blocked attempts don't extend the wait.
    QVERIFY(!limit.check(neighbour, start + 10min));
    QVERIFY(!limit.check(reading, start + 10min));
    QVERIFY(limit.check(join, start + 1h - 1s));
    QVERIFY(!limit.check(join, start + 1h));

    // An account limit waits until the account is known; an address limit only looks before that.
    AccountLimit perAccount(1);
    AddressLimit perAddress(1);
    QVERIFY(!perAccount.check(reading, start) && !perAccount.check(reading, start));
    QVERIFY(!perAddress.check(reading, start) && perAddress.check(reading, start));
    reading.accountId = "someone";
    QVERIFY(!perAddress.check(reading, start));
    QVERIFY(!perAccount.check(reading, start) && perAccount.check(reading, start));

    // Parallel requests can't slip past.
    SignInLimit shared(50);
    std::atomic<int> passed = 0;
    std::vector<std::thread> threads;
    for (int thread = 0; thread < 8; ++thread) {
        threads.emplace_back([&]() {
            for (int attempt = 0; attempt < 100; ++attempt) {
                passed += !shared.check({"POST", "/v1/auth/sign-in", "203.0.113.1", {}}, start);
            }
        });
    }
    for (std::thread& thread : threads) {
        thread.join();
    }
    QCOMPARE(passed.load(), 50);
}

// Only announces the body, so an answer shows the server did not wait to read it.
void IdentityRelationshipTests::oversizedRequestsAreRefusedEarly() {
    QTcpSocket socket;
    socket.connectToHost(QHostAddress::LocalHost, port_);
    QTRY_COMPARE(socket.state(), QAbstractSocket::ConnectedState);
    socket.write("POST /v1/posts HTTP/1.1\r\nHost: localhost\r\nContent-Type: multipart/form-data; boundary=x\r\nContent-Length: 52428800\r\n\r\n");
    QByteArray answer;
    QTRY_VERIFY_WITH_TIMEOUT((answer += socket.readAll()).contains("\r\n"), 5000);
    QVERIFY2(answer.startsWith("HTTP/1.1 413"), answer.constData());
}

void IdentityRelationshipTests::requestLimitsOverHttp() {
    const TestDevice device;
    QCOMPARE(join(device, serverInvitation(), "Limited").status, 201);
    const auto other = bootstrapUser(QStringLiteral("limited-other"), QStringLiteral("Other"));
    QVERIFY(other);

    const quint16 mainPort = port_;
    const auto restorePort = qScopeGuard([&]() { port_ = mainPort; });
    RequestLimits limits;
    limits.push_back(std::make_unique<ChallengeLimit>(5));
    limits.push_back(std::make_unique<JoinLimit>(2));
    limits.push_back(std::make_unique<SignInLimit>(1));
    limits.push_back(std::make_unique<AccountLimit>(6));
    limits.push_back(std::make_unique<InviteLimit>(2));
    Api api(databaseUrl_, QString::fromLatin1(kServerUrl), QByteArrayLiteral("server-test-cursor-secret-0123456789"),
        mediaDir_.path(), {}, std::move(limits), *ClientAddress::fromSetting("127.0.0.1"));
    QHttpServer server;
    QVERIFY(api.registerRoutes(server));
    auto* tcpServer = new QTcpServer();
    QVERIFY(tcpServer->listen(QHostAddress::LocalHost, 0) && server.bind(tcpServer));
    port_ = tcpServer->serverPort();

    const HttpResponse signedIn = signIn(device);
    QCOMPARE(signedIn.status, 200);
    const QByteArray token = signedIn.json.value("token").toString().toLatin1();
    QCOMPARE(signIn(device).status, 429);
    // Guessing codes stops working, even with a real code at the end.
    QCOMPARE(join(TestDevice(), "GUESS-1", "Eve").status, 410);
    QCOMPARE(join(TestDevice(), "GUESS-2", "Eve").status, 410);
    const HttpResponse blocked = join(TestDevice(), serverInvitation(), "Eve");
    QCOMPARE(blocked.status, 429);
    QCOMPARE(blocked.json.value("code").toString(), QStringLiteral("rate_limited"));
    QVERIFY(blocked.json.value("message").toString().contains("join"));
    QCOMPARE(request("POST", "/v1/auth/challenges").status, 429);
    // The proxy says this one comes from elsewhere.
    QCOMPARE(requestRaw("POST", "/v1/auth/challenges", {}, {}, {{"Content-Type", "application/json"}, {"X-Forwarded-For", "203.0.113.9"}}).status, 201);

    QVERIFY(!createInvitationCode(token).isEmpty() && !createInvitationCode(token).isEmpty());
    QCOMPARE(request("POST", "/v1/invitations", token).status, 429);
    QCOMPARE(request("GET", "/v1/invitations", token).status, 200);
    QCOMPARE(request("GET", "/v1/me", token).status, 200);
    QCOMPARE(request("GET", "/v1/me", token).status, 200);
    QNetworkReply* reply = startRequestRaw("GET", "/v1/me", token, {}, {});
    QSignalSpy finished(reply, &QNetworkReply::finished);
    QVERIFY(finished.wait());
    const int wait = reply->rawHeader("Retry-After").toInt();
    QVERIFY(wait > 0 && wait <= 60);
    QCOMPARE(finishReply(reply).status, 429);
    QCOMPARE(request("GET", "/v1/me", other->token).status, 200);
}

void IdentityRelationshipTests::clientAddress_data() {
    QTest::addColumn<QString>("trusted");
    QTest::addColumn<QString>("peer");
    QTest::addColumn<QByteArray>("forwarded");
    QTest::addColumn<QString>("expected");
    QTest::newRow("direct") << "" << "203.0.113.1" << QByteArray() << "203.0.113.1";
    QTest::newRow("header from a stranger") << "127.0.0.1" << "203.0.113.1" << QByteArray("198.51.100.7") << "203.0.113.1";
    QTest::newRow("header without trusted proxies") << "" << "127.0.0.1" << QByteArray("198.51.100.7") << "127.0.0.1";
    QTest::newRow("behind a proxy") << "127.0.0.1, 172.16.0.0/12" << "172.18.0.1" << QByteArray("198.51.100.7") << "198.51.100.7";
    QTest::newRow("visitor adds a false address") << "172.16.0.0/12" << "172.18.0.1" << QByteArray("1.2.3.4, 198.51.100.7") << "198.51.100.7";
    QTest::newRow("two proxies") << "127.0.0.1,172.16.0.0/12" << "127.0.0.1" << QByteArray("198.51.100.7, 172.18.0.1") << "198.51.100.7";
    QTest::newRow("broken header") << "127.0.0.1" << "127.0.0.1" << QByteArray("nonsense") << "127.0.0.1";
    QTest::newRow("ipv4 written as ipv6") << "127.0.0.1" << "::ffff:127.0.0.1" << QByteArray("198.51.100.7") << "198.51.100.7";
    QTest::newRow("ipv6 home network") << "" << "2001:db8:1:2:aaaa::1" << QByteArray() << "2001:db8:1:2::";
}

void IdentityRelationshipTests::clientAddress() {
    QFETCH(QString, trusted);
    QFETCH(QString, peer);
    QFETCH(QByteArray, forwarded);
    QFETCH(QString, expected);
    const auto address = ClientAddress::fromSetting(trusted);
    QVERIFY(address);
    QCOMPARE(address->resolve(QHostAddress(peer), forwarded), expected);
    QVERIFY(!ClientAddress::fromSetting("not-an-address"));
}

void IdentityRelationshipTests::serverAddress_data() {
    QTest::addColumn<QString>("written");
    QTest::addColumn<QString>("address");
    QTest::newRow("plain") << "https://board.test" << "https://board.test";
    QTest::newRow("slash and capitals") << " HTTPS://Board.Test/ " << "https://board.test";
    QTest::newRow("standard port") << "https://board.test:443" << "https://board.test";
    QTest::newRow("own port") << "http://127.0.0.1:8080/" << "http://127.0.0.1:8080";
    QTest::newRow("no scheme") << "board.test" << "";
    QTest::newRow("other scheme") << "ftp://board.test" << "";
}

void IdentityRelationshipTests::serverAddress() {
    QFETCH(QString, written);
    QFETCH(QString, address);
    QCOMPARE(LoginService::normalizedUrl(written), address);
}

void IdentityRelationshipTests::invitationExpiryAndCancellation() {
    const auto alice = bootstrapUser(QStringLiteral("expiry-alice"), QStringLiteral("Expiry Alice"));
    const auto bob = bootstrapUser(QStringLiteral("expiry-bob"), QStringLiteral("Expiry Bob"));
    const auto carol = bootstrapUser(QStringLiteral("expiry-carol"), QStringLiteral("Expiry Carol"));
    QVERIFY(alice.has_value());
    QVERIFY(bob.has_value());
    QVERIFY(carol.has_value());

    QString invitationId;
    const HttpResponse created = request(QByteArrayLiteral("POST"), QStringLiteral("/v1/invitations"), alice->token);
    QCOMPARE(created.status, 201);
    invitationId = created.json.value(QStringLiteral("id")).toString();
    const QString code = created.json.value(QStringLiteral("code")).toString();
    QVERIFY(QRegularExpression(QStringLiteral("^[A-Za-z0-9_-]{1,256}$")).match(code).hasMatch());
    QCOMPARE(created.json.value(QStringLiteral("status")).toString(), QStringLiteral("active"));
    QCOMPARE(created.json.value(QStringLiteral("inviter")).toObject().value(QStringLiteral("id")).toString(), alice->id);
    QVERIFY(!invitationId.isEmpty());

    const QDateTime createdAt = QDateTime::fromString(created.json.value(QStringLiteral("createdAt")).toString(), Qt::ISODate);
    const QDateTime expiresAt = QDateTime::fromString(created.json.value(QStringLiteral("expiresAt")).toString(), Qt::ISODate);
    QVERIFY(createdAt.isValid());
    QVERIFY(expiresAt.isValid());
    QCOMPARE(createdAt.secsTo(expiresAt), 24 * 60 * 60);

    const HttpResponse list = request(QByteArrayLiteral("GET"), QStringLiteral("/v1/invitations"), alice->token);
    QCOMPARE(list.status, 200);
    const QJsonArray listItems = list.json.value(QStringLiteral("items")).toArray();
    QCOMPARE(listItems.size(), 1);
    QCOMPARE(listItems.at(0).toObject().value(QStringLiteral("code")).toString(), code);

    const HttpResponse preview = requestJson(
        QByteArrayLiteral("POST"),
        QStringLiteral("/v1/invitations/preview"),
        bob->token,
        QJsonObject{{QStringLiteral("code"), code}});
    QCOMPARE(preview.status, 200);
    QCOMPARE(preview.json.value(QStringLiteral("inviter")).toObject().value(QStringLiteral("id")).toString(), alice->id);
    QCOMPARE(preview.json.value(QStringLiteral("inviter")).toObject().value(QStringLiteral("displayName")).toString(), QStringLiteral("Expiry Alice"));
    QCOMPARE(preview.json.value(QStringLiteral("expiresAt")).toString(), created.json.value(QStringLiteral("expiresAt")).toString());

    const HttpResponse afterPreviewList = request(QByteArrayLiteral("GET"), QStringLiteral("/v1/invitations"), alice->token);
    QCOMPARE(afterPreviewList.json.value(QStringLiteral("items")).toArray().size(), 1);

    QString dbError;
    PgConnection connection = PgConnection::open(databaseUrl_, &dbError);
    QVERIFY2(connection.isOpen(), qPrintable(dbError));
    PgConnection waiter = PgConnection::open(databaseUrl_, &dbError);
    QVERIFY2(waiter.isOpen(), qPrintable(dbError));
    QVERIFY(waiter.exec(QByteArrayLiteral("SET statement_timeout = '10s'")).ok());
    QVERIFY(connection.exec(QByteArrayLiteral("SET statement_timeout = '6s'")).ok());
    PgResult expired = connection.execParams(
        QByteArrayLiteral("UPDATE invitations SET created_at = now() - interval '24 hours' + interval '2 seconds', "
                          "expires_at = now() + interval '2 seconds' WHERE id = $1::uuid"),
        {invitationId.toUtf8()});
    QVERIFY(expired.ok());

    PgTransaction holder(connection);
    QVERIFY(holder.ok());
    QVERIFY(connection.execParams(QByteArrayLiteral("SELECT id FROM invitations WHERE id = $1 FOR UPDATE"),
                                  {invitationId.toUtf8()}).rows() == 1);
    Account caller;
    caller.id = bob->id;
    auto attempt = std::async(std::launch::async, [&] { return acceptInvitation(waiter, caller, code); });
    const auto blocked = connection.exec(QByteArrayLiteral(
        "DO $$ BEGIN WHILE NOT EXISTS (SELECT FROM pg_locks WHERE NOT granted "
        "AND pg_backend_pid() = ANY(pg_blocking_pids(pid))) LOOP PERFORM pg_sleep(0.01); END LOOP; END $$"));
    QVERIFY2(blocked.ok(), qPrintable(blocked.errorMessage()));
    const auto elapsed = connection.execParams(QByteArrayLiteral(
        "SELECT pg_sleep_until(expires_at) FROM invitations WHERE id = $1 AND clock_timestamp() < expires_at"),
        {invitationId.toUtf8()});
    QCOMPARE(elapsed.rows(), 1);
    QVERIFY(holder.commit());
    const auto result = attempt.get();
    QCOMPARE(result.status, 410);
    QCOMPARE(result.body.value(QStringLiteral("code")).toString(), QStringLiteral("invitation_unavailable"));
    const auto untouched = connection.execParams(QByteArrayLiteral(
        "SELECT id FROM invitations WHERE id = $1 AND accepted_at IS NULL AND acceptor_id IS NULL "
        "AND NOT EXISTS (SELECT FROM friendships WHERE account_low = LEAST(inviter_id, $2::uuid) "
        "AND account_high = GREATEST(inviter_id, $2::uuid))"), {invitationId.toUtf8(), bob->id.toUtf8()});
    QCOMPARE(untouched.rows(), 1);

    const HttpResponse expiredPreview = requestJson(
        QByteArrayLiteral("POST"),
        QStringLiteral("/v1/invitations/preview"),
        bob->token,
        QJsonObject{{QStringLiteral("code"), code}});
    QCOMPARE(expiredPreview.status, 410);
    QCOMPARE(expiredPreview.json.value(QStringLiteral("code")).toString(), QStringLiteral("invitation_unavailable"));

    const HttpResponse expiredAccept = requestJson(
        QByteArrayLiteral("POST"),
        QStringLiteral("/v1/invitations/accept"),
        bob->token,
        QJsonObject{{QStringLiteral("code"), code}});
    QCOMPARE(expiredAccept.status, 410);
    QCOMPARE(expiredAccept.json.value(QStringLiteral("code")).toString(), QStringLiteral("invitation_unavailable"));

    const HttpResponse listAfterExpiry = request(QByteArrayLiteral("GET"), QStringLiteral("/v1/invitations"), alice->token);
    QCOMPARE(listAfterExpiry.json.value(QStringLiteral("items")).toArray().size(), 0);

    const HttpResponse cancelExpired = request(
        QByteArrayLiteral("DELETE"),
        QStringLiteral("/v1/invitations/%1").arg(invitationId),
        alice->token);
    QCOMPARE(cancelExpired.status, 204);

    QString secondId;
    const QString secondCode = createInvitationCode(alice->token, &secondId);
    QVERIFY(!secondCode.isEmpty());

    const HttpResponse cancelOther = request(
        QByteArrayLiteral("DELETE"),
        QStringLiteral("/v1/invitations/%1").arg(secondId),
        bob->token);
    QCOMPARE(cancelOther.status, 404);
    QCOMPARE(cancelOther.json.value(QStringLiteral("code")).toString(), QStringLiteral("invitation_not_found"));

    const HttpResponse cancelMissing = request(
        QByteArrayLiteral("DELETE"),
        QStringLiteral("/v1/invitations/%1").arg(QStringLiteral("99999999-9999-4999-8999-999999999999")),
        alice->token);
    QCOMPARE(cancelMissing.status, 404);

    const HttpResponse cancelInvalid = request(
        QByteArrayLiteral("DELETE"),
        QStringLiteral("/v1/invitations/not-a-uuid"),
        alice->token);
    QCOMPARE(cancelInvalid.status, 404);
    QCOMPARE(cancelInvalid.json.value(QStringLiteral("code")).toString(), QStringLiteral("invitation_not_found"));

    const HttpResponse cancel = request(
        QByteArrayLiteral("DELETE"),
        QStringLiteral("/v1/invitations/%1").arg(secondId),
        alice->token);
    QCOMPARE(cancel.status, 204);

    const HttpResponse canceledPreview = requestJson(
        QByteArrayLiteral("POST"),
        QStringLiteral("/v1/invitations/preview"),
        bob->token,
        QJsonObject{{QStringLiteral("code"), secondCode}});
    QCOMPARE(canceledPreview.status, 410);

    const HttpResponse canceledAccept = requestJson(
        QByteArrayLiteral("POST"),
        QStringLiteral("/v1/invitations/accept"),
        bob->token,
        QJsonObject{{QStringLiteral("code"), secondCode}});
    QCOMPARE(canceledAccept.status, 410);

    const HttpResponse cancelAgain = request(
        QByteArrayLiteral("DELETE"),
        QStringLiteral("/v1/invitations/%1").arg(secondId),
        alice->token);
    QCOMPARE(cancelAgain.status, 204);

    const HttpResponse badBody = requestJson(
        QByteArrayLiteral("POST"),
        QStringLiteral("/v1/invitations/preview"),
        bob->token,
        QJsonObject{{QStringLiteral("code"), QStringLiteral("bad code!")}});
    QCOMPARE(badBody.status, 400);
    QCOMPARE(badBody.json.value(QStringLiteral("code")).toString(), QStringLiteral("validation_failed"));

    const HttpResponse extraField = requestJson(
        QByteArrayLiteral("POST"),
        QStringLiteral("/v1/invitations/preview"),
        bob->token,
        QJsonObject{{QStringLiteral("code"), secondCode}, {QStringLiteral("extra"), true}});
    QCOMPARE(extraField.status, 400);

    Q_UNUSED(carol);
}

void IdentityRelationshipTests::invitationAcceptanceAndSelfInvite() {
    const auto alice = bootstrapUser(QStringLiteral("accept-alice"), QStringLiteral("Accept Alice"));
    const auto bob = bootstrapUser(QStringLiteral("accept-bob"), QStringLiteral("Accept Bob"));
    const auto carol = bootstrapUser(QStringLiteral("accept-carol"), QStringLiteral("Accept Carol"));
    QVERIFY(alice.has_value());
    QVERIFY(bob.has_value());
    QVERIFY(carol.has_value());

    QString firstId;
    const QString firstCode = createInvitationCode(alice->token, &firstId);
    QVERIFY(!firstCode.isEmpty());

    const HttpResponse selfPreview = requestJson(
        QByteArrayLiteral("POST"),
        QStringLiteral("/v1/invitations/preview"),
        alice->token,
        QJsonObject{{QStringLiteral("code"), firstCode}});
    QCOMPARE(selfPreview.status, 200);

    const HttpResponse selfAccept = requestJson(
        QByteArrayLiteral("POST"),
        QStringLiteral("/v1/invitations/accept"),
        alice->token,
        QJsonObject{{QStringLiteral("code"), firstCode}});
    QCOMPARE(selfAccept.status, 422);
    QCOMPARE(selfAccept.json.value(QStringLiteral("code")).toString(), QStringLiteral("self_invite"));

    const HttpResponse bobPreview = requestJson(
        QByteArrayLiteral("POST"),
        QStringLiteral("/v1/invitations/preview"),
        bob->token,
        QJsonObject{{QStringLiteral("code"), firstCode}});
    QCOMPARE(bobPreview.status, 200);

    const HttpResponse accepted = requestJson(
        QByteArrayLiteral("POST"),
        QStringLiteral("/v1/invitations/accept"),
        bob->token,
        QJsonObject{{QStringLiteral("code"), firstCode}});
    QCOMPARE(accepted.status, 201);
    QVERIFY(!accepted.json.value(QStringLiteral("id")).toString().isEmpty());
    QCOMPARE(accepted.json.value(QStringLiteral("friend")).toObject().value(QStringLiteral("id")).toString(), alice->id);
    QCOMPARE(accepted.json.value(QStringLiteral("friend")).toObject().value(QStringLiteral("displayName")).toString(), QStringLiteral("Accept Alice"));
    QVERIFY(!accepted.json.value(QStringLiteral("friendsSince")).toString().isEmpty());

    const HttpResponse bobFriends = request(QByteArrayLiteral("GET"), QStringLiteral("/v1/friends"), bob->token);
    QCOMPARE(bobFriends.status, 200);
    const QJsonArray bobFriendItems = bobFriends.json.value(QStringLiteral("items")).toArray();
    QCOMPARE(bobFriendItems.size(), 1);
    QCOMPARE(bobFriendItems.at(0).toObject().value(QStringLiteral("friend")).toObject().value(QStringLiteral("id")).toString(), alice->id);

    const HttpResponse aliceFriends = request(QByteArrayLiteral("GET"), QStringLiteral("/v1/friends"), alice->token);
    QCOMPARE(aliceFriends.status, 200);
    QCOMPARE(aliceFriends.json.value(QStringLiteral("items")).toArray().size(), 1);

    const HttpResponse reuse = requestJson(
        QByteArrayLiteral("POST"),
        QStringLiteral("/v1/invitations/accept"),
        bob->token,
        QJsonObject{{QStringLiteral("code"), firstCode}});
    QCOMPARE(reuse.status, 410);
    QCOMPARE(reuse.json.value(QStringLiteral("code")).toString(), QStringLiteral("invitation_unavailable"));

    const HttpResponse cancelAccepted = request(
        QByteArrayLiteral("DELETE"),
        QStringLiteral("/v1/invitations/%1").arg(firstId),
        alice->token);
    QCOMPARE(cancelAccepted.status, 409);
    QCOMPARE(cancelAccepted.json.value(QStringLiteral("code")).toString(), QStringLiteral("invitation_not_cancelable"));

    QString duplicateId;
    const QString duplicateCode = createInvitationCode(alice->token, &duplicateId);
    QVERIFY(!duplicateCode.isEmpty());

    const HttpResponse duplicate = requestJson(
        QByteArrayLiteral("POST"),
        QStringLiteral("/v1/invitations/accept"),
        bob->token,
        QJsonObject{{QStringLiteral("code"), duplicateCode}});
    QCOMPARE(duplicate.status, 409);
    QCOMPARE(duplicate.json.value(QStringLiteral("code")).toString(), QStringLiteral("already_friends"));

    const HttpResponse aliceList = request(QByteArrayLiteral("GET"), QStringLiteral("/v1/invitations"), alice->token);
    QCOMPARE(aliceList.json.value(QStringLiteral("items")).toArray().size(), 1);
    QCOMPARE(aliceList.json.value(QStringLiteral("items")).toArray().at(0).toObject().value(QStringLiteral("code")).toString(), duplicateCode);

    QString thirdId;
    const QString thirdCode = createInvitationCode(alice->token, &thirdId);
    QVERIFY(!thirdCode.isEmpty());
    const HttpResponse carolAccepted = requestJson(
        QByteArrayLiteral("POST"),
        QStringLiteral("/v1/invitations/accept"),
        carol->token,
        QJsonObject{{QStringLiteral("code"), thirdCode}});
    QCOMPARE(carolAccepted.status, 201);
    QCOMPARE(carolAccepted.json.value(QStringLiteral("friend")).toObject().value(QStringLiteral("id")).toString(), alice->id);

    const HttpResponse unknownCode = requestJson(
        QByteArrayLiteral("POST"),
        QStringLiteral("/v1/invitations/accept"),
        bob->token,
        QJsonObject{{QStringLiteral("code"), QStringLiteral("NO-SUCH-CODE")}});
    QCOMPARE(unknownCode.status, 410);
}

void IdentityRelationshipTests::friendshipAndBlocks() {
    const auto alice = bootstrapUser(QStringLiteral("block-alice"), QStringLiteral("Block Alice"));
    const auto bob = bootstrapUser(QStringLiteral("block-bob"), QStringLiteral("Block Bob"));
    const auto carol = bootstrapUser(QStringLiteral("block-carol"), QStringLiteral("Block Carol"));
    QVERIFY(alice.has_value());
    QVERIFY(bob.has_value());
    QVERIFY(carol.has_value());

    const auto makeFriends = [&](const TestUser& inviter, const TestUser& acceptor) -> bool {
        const QString code = createInvitationCode(inviter.token);
        if (code.isEmpty()) {
            return false;
        }
        const HttpResponse response = requestJson(
            QByteArrayLiteral("POST"),
            QStringLiteral("/v1/invitations/accept"),
            acceptor.token,
            QJsonObject{{QStringLiteral("code"), code}});
        return response.status == 201;
    };
    QVERIFY(makeFriends(*alice, *bob));
    QVERIFY(makeFriends(*alice, *carol));

    const HttpResponse aliceFriends = request(QByteArrayLiteral("GET"), QStringLiteral("/v1/friends"), alice->token);
    QCOMPARE(aliceFriends.status, 200);
    QCOMPARE(aliceFriends.json.value(QStringLiteral("items")).toArray().size(), 2);

    const HttpResponse removeCarol = request(
        QByteArrayLiteral("DELETE"),
        QStringLiteral("/v1/friendships/%1").arg(carol->id),
        alice->token);
    QCOMPARE(removeCarol.status, 204);
    const HttpResponse removeCarolAgain = request(
        QByteArrayLiteral("DELETE"),
        QStringLiteral("/v1/friendships/%1").arg(carol->id),
        alice->token);
    QCOMPARE(removeCarolAgain.status, 204);
    const HttpResponse removeUnknown = request(
        QByteArrayLiteral("DELETE"),
        QStringLiteral("/v1/friendships/%1").arg(QStringLiteral("88888888-8888-4888-8888-888888888888")),
        alice->token);
    QCOMPARE(removeUnknown.status, 204);
    const HttpResponse removeInvalid = request(
        QByteArrayLiteral("DELETE"),
        QStringLiteral("/v1/friendships/not-a-uuid"),
        alice->token);
    QCOMPARE(removeInvalid.status, 204);

    const HttpResponse carolFriends = request(QByteArrayLiteral("GET"), QStringLiteral("/v1/friends"), carol->token);
    QCOMPARE(carolFriends.status, 200);
    QCOMPARE(carolFriends.json.value(QStringLiteral("items")).toArray().size(), 0);
    const HttpResponse aliceFriendsAfterRemove = request(QByteArrayLiteral("GET"), QStringLiteral("/v1/friends"), alice->token);
    QCOMPARE(aliceFriendsAfterRemove.json.value(QStringLiteral("items")).toArray().size(), 1);

    const HttpResponse blockSelf = requestJson(
        QByteArrayLiteral("POST"),
        QStringLiteral("/v1/blocks"),
        alice->token,
        QJsonObject{{QStringLiteral("accountId"), alice->id}});
    QCOMPARE(blockSelf.status, 422);
    QCOMPARE(blockSelf.json.value(QStringLiteral("code")).toString(), QStringLiteral("self_block"));

    const HttpResponse blockUnknown = requestJson(
        QByteArrayLiteral("POST"),
        QStringLiteral("/v1/blocks"),
        alice->token,
        QJsonObject{{QStringLiteral("accountId"), QStringLiteral("77777777-7777-4777-8777-777777777777")}});
    QCOMPARE(blockUnknown.status, 404);
    QCOMPARE(blockUnknown.json.value(QStringLiteral("code")).toString(), QStringLiteral("account_not_found"));

    const HttpResponse blockBob = requestJson(
        QByteArrayLiteral("POST"),
        QStringLiteral("/v1/blocks"),
        alice->token,
        QJsonObject{{QStringLiteral("accountId"), bob->id}});
    QCOMPARE(blockBob.status, 204);

    const HttpResponse repeatBlock = requestJson(
        QByteArrayLiteral("POST"),
        QStringLiteral("/v1/blocks"),
        alice->token,
        QJsonObject{{QStringLiteral("accountId"), bob->id}});
    QCOMPARE(repeatBlock.status, 204);

    const HttpResponse aliceBlocks = request(QByteArrayLiteral("GET"), QStringLiteral("/v1/blocks"), alice->token);
    QCOMPARE(aliceBlocks.status, 200);
    const QJsonArray blockItems = aliceBlocks.json.value(QStringLiteral("items")).toArray();
    QCOMPARE(blockItems.size(), 1);
    QCOMPARE(blockItems.at(0).toObject().value(QStringLiteral("account")).toObject().value(QStringLiteral("id")).toString(), bob->id);
    QVERIFY(!blockItems.at(0).toObject().value(QStringLiteral("blockedAt")).toString().isEmpty());

    const HttpResponse aliceFriendsAfterBlock = request(QByteArrayLiteral("GET"), QStringLiteral("/v1/friends"), alice->token);
    QCOMPARE(aliceFriendsAfterBlock.json.value(QStringLiteral("items")).toArray().size(), 0);
    const HttpResponse bobFriendsAfterBlock = request(QByteArrayLiteral("GET"), QStringLiteral("/v1/friends"), bob->token);
    QCOMPARE(bobFriendsAfterBlock.json.value(QStringLiteral("items")).toArray().size(), 0);

    QString blockedInviteId;
    const QString blockedCode = createInvitationCode(alice->token, &blockedInviteId);
    QVERIFY(!blockedCode.isEmpty());
    const HttpResponse blockedPreview = requestJson(
        QByteArrayLiteral("POST"),
        QStringLiteral("/v1/invitations/preview"),
        bob->token,
        QJsonObject{{QStringLiteral("code"), blockedCode}});
    QCOMPARE(blockedPreview.status, 403);
    QCOMPARE(blockedPreview.json.value(QStringLiteral("code")).toString(), QStringLiteral("blocked"));
    const HttpResponse blockedAccept = requestJson(
        QByteArrayLiteral("POST"),
        QStringLiteral("/v1/invitations/accept"),
        bob->token,
        QJsonObject{{QStringLiteral("code"), blockedCode}});
    QCOMPARE(blockedAccept.status, 403);
    QCOMPARE(blockedAccept.json.value(QStringLiteral("code")).toString(), QStringLiteral("blocked"));

    QString dbError;
    PgConnection connection = PgConnection::open(databaseUrl_, &dbError);
    QVERIFY2(connection.isOpen(), qPrintable(dbError));
    {
        PgTransaction transaction(connection);
        QVERIFY(transaction.ok());
        QVERIFY(!lockAndAuthorizeSend(connection, alice->id, bob->id));
        transaction.rollback();
    }

    const HttpResponse bobBlocksAlice = requestJson(
        QByteArrayLiteral("POST"),
        QStringLiteral("/v1/blocks"),
        bob->token,
        QJsonObject{{QStringLiteral("accountId"), alice->id}});
    QCOMPARE(bobBlocksAlice.status, 204);
    const HttpResponse aliceBlocksDirectional = request(QByteArrayLiteral("GET"), QStringLiteral("/v1/blocks"), alice->token);
    QCOMPARE(aliceBlocksDirectional.json.value(QStringLiteral("items")).toArray().size(), 1);
    const HttpResponse bobBlocksList = request(QByteArrayLiteral("GET"), QStringLiteral("/v1/blocks"), bob->token);
    QCOMPARE(bobBlocksList.json.value(QStringLiteral("items")).toArray().size(), 1);
    QCOMPARE(bobBlocksList.json.value(QStringLiteral("items")).toArray().at(0).toObject().value(QStringLiteral("account")).toObject().value(QStringLiteral("id")).toString(), alice->id);

    const HttpResponse unblockBobByAlice = request(
        QByteArrayLiteral("DELETE"),
        QStringLiteral("/v1/blocks/%1").arg(bob->id),
        alice->token);
    QCOMPARE(unblockBobByAlice.status, 204);
    const HttpResponse unblockUnknown = request(
        QByteArrayLiteral("DELETE"),
        QStringLiteral("/v1/blocks/%1").arg(QStringLiteral("66666666-6666-4666-8666-666666666666")),
        alice->token);
    QCOMPARE(unblockUnknown.status, 204);
    const HttpResponse unblockInvalid = request(
        QByteArrayLiteral("DELETE"),
        QStringLiteral("/v1/blocks/not-a-uuid"),
        alice->token);
    QCOMPARE(unblockInvalid.status, 204);
    const HttpResponse bobBlocksStill = request(QByteArrayLiteral("GET"), QStringLiteral("/v1/blocks"), bob->token);
    QCOMPARE(bobBlocksStill.json.value(QStringLiteral("items")).toArray().size(), 1);
    {
        PgTransaction transaction(connection);
        QVERIFY(transaction.ok());
        QVERIFY(!lockAndAuthorizeSend(connection, alice->id, bob->id));
        transaction.rollback();
    }

    const HttpResponse unblockAliceByBob = request(
        QByteArrayLiteral("DELETE"),
        QStringLiteral("/v1/blocks/%1").arg(alice->id),
        bob->token);
    QCOMPARE(unblockAliceByBob.status, 204);
    const HttpResponse bobBlocksEmpty = request(QByteArrayLiteral("GET"), QStringLiteral("/v1/blocks"), bob->token);
    QCOMPARE(bobBlocksEmpty.json.value(QStringLiteral("items")).toArray().size(), 0);
    const HttpResponse bobFriendsStillEmpty = request(QByteArrayLiteral("GET"), QStringLiteral("/v1/friends"), bob->token);
    QCOMPARE(bobFriendsStillEmpty.json.value(QStringLiteral("items")).toArray().size(), 0);
    {
        PgTransaction transaction(connection);
        QVERIFY(transaction.ok());
        QVERIFY(!lockAndAuthorizeSend(connection, alice->id, bob->id));
        transaction.rollback();
    }

    QVERIFY(makeFriends(*alice, *bob));
    const HttpResponse bobFriendsRestored = request(QByteArrayLiteral("GET"), QStringLiteral("/v1/friends"), bob->token);
    QCOMPARE(bobFriendsRestored.json.value(QStringLiteral("items")).toArray().size(), 1);
}

void IdentityRelationshipTests::removalDuringSend() {
    const auto alice = bootstrapUser(QStringLiteral("send-alice"), QStringLiteral("Send Alice"));
    const auto bob = bootstrapUser(QStringLiteral("send-bob"), QStringLiteral("Send Bob"));
    QVERIFY(alice.has_value());
    QVERIFY(bob.has_value());

    const QString code = createInvitationCode(alice->token);
    QVERIFY(!code.isEmpty());
    const HttpResponse accepted = requestJson(
        QByteArrayLiteral("POST"),
        QStringLiteral("/v1/invitations/accept"),
        bob->token,
        QJsonObject{{QStringLiteral("code"), code}});
    QCOMPARE(accepted.status, 201);

    QString dbError;
    PgConnection senderConnection = PgConnection::open(databaseUrl_, &dbError);
    QVERIFY2(senderConnection.isOpen(), qPrintable(dbError));
    PgConnection removerConnection = PgConnection::open(databaseUrl_, &dbError);
    QVERIFY2(removerConnection.isOpen(), qPrintable(dbError));

    {
        PgTransaction transaction(senderConnection);
        QVERIFY(transaction.ok());
        QVERIFY(lockAndAuthorizeSend(senderConnection, alice->id, bob->id));

        std::atomic<bool> started{false};
        std::atomic<bool> finished{false};
        std::thread remover([&]() {
            started.store(true);
            PgResult removed = removerConnection.execParams(
                QByteArrayLiteral("DELETE FROM friendships WHERE account_low = LEAST($1::uuid, $2::uuid) AND account_high = GREATEST($1::uuid, $2::uuid)"),
                {alice->id.toUtf8(), bob->id.toUtf8()});
            if (removed.ok()) {
                finished.store(true);
            }
        });

        while (!started.load()) {
            std::this_thread::yield();
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        const bool finishedBeforeCommit = finished.load();
        transaction.commit();
        remover.join();
        QVERIFY(!finishedBeforeCommit);
        QVERIFY(finished.load());
    }

    {
        PgTransaction transaction(senderConnection);
        QVERIFY(transaction.ok());
        QVERIFY(!lockAndAuthorizeSend(senderConnection, alice->id, bob->id));
        transaction.rollback();
    }

    const HttpResponse bobFriends = request(QByteArrayLiteral("GET"), QStringLiteral("/v1/friends"), bob->token);
    QCOMPARE(bobFriends.status, 200);
    QCOMPARE(bobFriends.json.value(QStringLiteral("items")).toArray().size(), 0);
}

void IdentityRelationshipTests::noteDeliveryAndRetry() {
    const auto alice = bootstrapUser(QStringLiteral("post-alice"), QStringLiteral("Post Alice"));
    const auto bob = bootstrapUser(QStringLiteral("post-bob"), QStringLiteral("Post Bob"));
    const auto carol = bootstrapUser(QStringLiteral("post-carol"), QStringLiteral("Post Carol"));
    const auto dave = bootstrapUser(QStringLiteral("post-dave"), QStringLiteral("Post Dave"));
    QVERIFY(alice.has_value());
    QVERIFY(bob.has_value());
    QVERIFY(carol.has_value());
    QVERIFY(dave.has_value());
    QVERIFY(makeFriends(*alice, *bob));
    QVERIFY(makeFriends(*alice, *carol));
    QVERIFY(makeFriends(*carol, *bob));

    const QByteArray key = QByteArrayLiteral("6f1c2d8a-4b3e-4f5a-9c7d-1e2f3a4b5c6d");
    const QString note = QStringLiteral("Hello Bob from Alice.");
    const HttpResponse created = sendNote(alice->token, key, bob->id, note);
    QCOMPARE(created.status, 201);
    const QString postId = created.json.value(QStringLiteral("id")).toString();
    QVERIFY(!postId.isEmpty());
    QCOMPARE(created.location, QByteArrayLiteral("/v1/posts/") + postId.toLatin1());
    QCOMPARE(created.idempotencyReplayed, QByteArrayLiteral("false"));
    QCOMPARE(created.json.value(QStringLiteral("sender")).toObject().value(QStringLiteral("id")).toString(), alice->id);
    QCOMPARE(created.json.value(QStringLiteral("sender")).toObject().value(QStringLiteral("displayName")).toString(), QStringLiteral("Post Alice"));
    QCOMPARE(created.json.value(QStringLiteral("recipient")).toObject().value(QStringLiteral("id")).toString(), bob->id);
    QCOMPARE(created.json.value(QStringLiteral("recipient")).toObject().value(QStringLiteral("displayName")).toString(), QStringLiteral("Post Bob"));
    QCOMPARE(created.json.value(QStringLiteral("note")).toString(), note);
    QVERIFY(created.json.value(QStringLiteral("media")).isNull());
    QVERIFY(!created.json.value(QStringLiteral("createdAt")).toString().isEmpty());

    const HttpResponse replayed = sendNote(alice->token, key, bob->id, note);
    QCOMPARE(replayed.status, 200);
    QCOMPARE(replayed.location, created.location);
    QCOMPARE(replayed.idempotencyReplayed, QByteArrayLiteral("true"));
    QCOMPARE(replayed.json.value(QStringLiteral("id")).toString(), postId);
    QCOMPARE(replayed.json.value(QStringLiteral("note")).toString(), note);

    QString dbError;
    PgConnection connection = PgConnection::open(databaseUrl_, &dbError);
    QVERIFY2(connection.isOpen(), qPrintable(dbError));
    PgResult count = connection.execParams(
        QByteArrayLiteral("SELECT count(*)::text FROM posts WHERE sender_id = $1::uuid AND idempotency_key = $2::uuid"),
        {alice->id.toUtf8(), key});
    QVERIFY(count.ok());
    QCOMPARE(count.value(0, 0), QStringLiteral("1"));

    // Discard the first response. Use the committed row, not that response, as the oracle.
    const auto lostKey = uuidForIndex(2).toLatin1();
    sendNote(alice->token, lostKey, bob->id, note);
    const auto committed = connection.execParams("SELECT id::text FROM posts WHERE sender_id = $1 AND idempotency_key = $2",
                                                 {alice->id.toUtf8(), lostKey});
    QVERIFY(committed.ok());
    QCOMPARE(committed.rows(), 1);
    const auto recovered = sendNote(alice->token, lostKey, bob->id, note);
    QCOMPARE(recovered.status, 200);
    QCOMPARE(recovered.idempotencyReplayed, QByteArrayLiteral("true"));
    QCOMPARE(recovered.json.value("id").toString(), committed.value(0, 0));

    const HttpResponse conflictNote = sendNote(alice->token, key, bob->id, QStringLiteral("Different note"));
    QCOMPARE(conflictNote.status, 409);
    QCOMPARE(conflictNote.json.value(QStringLiteral("code")).toString(), QStringLiteral("idempotency_conflict"));
    QCOMPARE(conflictNote.json.value(QStringLiteral("idempotencyKey")).toString(), QString::fromLatin1(key));

    const HttpResponse conflictRecipient = sendNote(alice->token, key, carol->id, note);
    QCOMPARE(conflictRecipient.status, 409);
    QCOMPARE(conflictRecipient.json.value(QStringLiteral("code")).toString(), QStringLiteral("idempotency_conflict"));

    const QByteArray secondKey = QByteArrayLiteral("7f1c2d8a-4b3e-4f5a-9c7d-1e2f3a4b5c6d");
    const HttpResponse second = sendNote(alice->token, secondKey, bob->id, note);
    QCOMPARE(second.status, 201);
    QVERIFY(second.json.value(QStringLiteral("id")).toString() != postId);

    const HttpResponse crossSender = sendNote(carol->token, key, bob->id, QStringLiteral("Cross sender."));
    QCOMPARE(crossSender.status, 201);
    QVERIFY(crossSender.json.value(QStringLiteral("id")).toString() != postId);

    QCOMPARE(sendNote(alice->token, QByteArrayLiteral("8f1c2d8a-4b3e-4f5a-9c7d-1e2f3a4b5c6d"), bob->id, QStringLiteral("   ")).status, 400);
    QCOMPARE(sendNote(alice->token, QByteArrayLiteral("9f1c2d8a-4b3e-4f5a-9c7d-1e2f3a4b5c6d"), bob->id, QString(), false).status, 400);
    QCOMPARE(sendNote(alice->token, QByteArrayLiteral("af1c2d8a-4b3e-4f5a-9c7d-1e2f3a4b5c6d"), bob->id, QString(2001, QLatin1Char('a'))).status, 400);
    QCOMPARE(sendNote(alice->token, key, bob->id, note, true, false).status, 400);
    QCOMPARE(sendNote(alice->token, QByteArrayLiteral("not-a-uuid"), bob->id, note).status, 400);
    QCOMPARE(sendNote(alice->token, QByteArrayLiteral("bf1c2d8a-4b3e-4f5a-9c7d-1e2f3a4b5c6d"), QStringLiteral("not-a-uuid"), note).status, 400);
    QCOMPARE(sendNote(alice->token, QByteArrayLiteral("cf1c2d8a-4b3e-4f5a-9c7d-1e2f3a4b5c6d"), alice->id, note).status, 403);
    QCOMPARE(sendNote(alice->token, QByteArrayLiteral("df1c2d8a-4b3e-4f5a-9c7d-1e2f3a4b5c6d"), dave->id, note).status, 403);
    QCOMPARE(sendNote(alice->token, QByteArrayLiteral("ef1c2d8a-4b3e-4f5a-9c7d-1e2f3a4b5c6d"), QStringLiteral("99999999-9999-4999-8999-999999999999"), note).status, 403);

    const QString emoji = QString::fromUcs4(U"\U0001F600", 1);
    const auto single = sendNote(alice->token, uuidForIndex(1).toLatin1(), bob->id, emoji);
    QCOMPARE(single.status, 201);
    QCOMPARE(single.json.value("note").toString(), emoji);
    QString maxNote;
    maxNote.reserve(2000 * emoji.size());
    for (int i = 0; i < 2000; ++i) {
        maxNote += emoji;
    }
    QString tooLongNote = maxNote;
    tooLongNote += emoji;
    QCOMPARE(sendNote(alice->token, QByteArrayLiteral("f01c2d8a-4b3e-4f5a-9c7d-1e2f3a4b5c6d"), bob->id, tooLongNote).status, 400);
    const HttpResponse maxPost = sendNote(alice->token, QByteArrayLiteral("f11c2d8a-4b3e-4f5a-9c7d-1e2f3a4b5c6d"), bob->id, maxNote);
    QCOMPARE(maxPost.status, 201);
    const QString maxPostId = maxPost.json.value(QStringLiteral("id")).toString();

    const HttpResponse bobDetail = request(QByteArrayLiteral("GET"), QStringLiteral("/v1/posts/%1").arg(postId), bob->token);
    QCOMPARE(bobDetail.status, 200);
    QCOMPARE(bobDetail.json.value(QStringLiteral("note")).toString(), note);
    const HttpResponse aliceDetail = request(QByteArrayLiteral("GET"), QStringLiteral("/v1/posts/%1").arg(postId), alice->token);
    QCOMPARE(aliceDetail.status, 200);
    const HttpResponse carolDetail = request(QByteArrayLiteral("GET"), QStringLiteral("/v1/posts/%1").arg(postId), carol->token);
    QCOMPARE(carolDetail.status, 404);
    QCOMPARE(carolDetail.json.value(QStringLiteral("code")).toString(), QStringLiteral("post_not_found"));
    const HttpResponse missingDetail = request(
        QByteArrayLiteral("GET"),
        QStringLiteral("/v1/posts/%1").arg(QStringLiteral("99999999-9999-4999-8999-999999999999")),
        bob->token);
    QCOMPARE(missingDetail.status, 404);
    QCOMPARE(missingDetail.json.value(QStringLiteral("code")).toString(), QStringLiteral("post_not_found"));
    QCOMPARE(missingDetail.raw, carolDetail.raw);

    const HttpResponse maxDetail = request(QByteArrayLiteral("GET"), QStringLiteral("/v1/posts/%1").arg(maxPostId), bob->token);
    QCOMPARE(maxDetail.status, 200);
    QCOMPARE(maxDetail.json.value(QStringLiteral("note")).toString().toStdU32String().size(), static_cast<size_t>(2000));

    const HttpResponse received = request(QByteArrayLiteral("GET"), QStringLiteral("/v1/posts/received?limit=50"), bob->token);
    QCOMPARE(received.status, 200);
    bool foundMaxPost = false;
    for (const QJsonValue& value : received.json.value(QStringLiteral("items")).toArray()) {
        const QJsonObject item = value.toObject();
        if (item.value(QStringLiteral("id")).toString() == maxPostId) {
            foundMaxPost = true;
            QCOMPARE(item.value(QStringLiteral("notePreview")).toString().toStdU32String().size(), static_cast<size_t>(160));
        }
    }
    QVERIFY(foundMaxPost);

    const HttpResponse sent = request(QByteArrayLiteral("GET"), QStringLiteral("/v1/posts/sent?limit=50"), alice->token);
    QCOMPARE(sent.status, 200);
    QVERIFY(sent.json.value(QStringLiteral("items")).toArray().size() >= 2);

    const HttpResponse hideTarget = sendNote(alice->token, QByteArrayLiteral("a21c2d8a-4b3e-4f5a-9c7d-1e2f3a4b5c6d"), bob->id, QStringLiteral("Hide or retract me."));
    QCOMPARE(hideTarget.status, 201);
    const QString hiddenPostId = hideTarget.json.value(QStringLiteral("id")).toString();
    PgResult hide = connection.execParams(
        QByteArrayLiteral("UPDATE posts SET recipient_hidden_at = now() WHERE id = $1::uuid"),
        {hiddenPostId.toUtf8()});
    QVERIFY(hide.ok());
    QCOMPARE(request(QByteArrayLiteral("GET"), QStringLiteral("/v1/posts/%1").arg(hiddenPostId), bob->token).status, 404);
    QCOMPARE(request(QByteArrayLiteral("GET"), QStringLiteral("/v1/posts/%1").arg(hiddenPostId), alice->token).status, 200);
    const HttpResponse bobAfterHide = request(QByteArrayLiteral("GET"), QStringLiteral("/v1/posts/received?limit=50"), bob->token);
    const HttpResponse aliceAfterHide = request(QByteArrayLiteral("GET"), QStringLiteral("/v1/posts/sent?limit=50"), alice->token);
    auto containsId = [](const HttpResponse& response, const QString& id) {
        for (const QJsonValue& value : response.json.value(QStringLiteral("items")).toArray()) {
            if (value.toObject().value(QStringLiteral("id")).toString() == id) {
                return true;
            }
        }
        return false;
    };
    QVERIFY(!containsId(bobAfterHide, hiddenPostId));
    QVERIFY(containsId(aliceAfterHide, hiddenPostId));

    PgResult retract = connection.execParams(
        QByteArrayLiteral("UPDATE posts SET retracted_at = now() WHERE id = $1::uuid"),
        {hiddenPostId.toUtf8()});
    QVERIFY(retract.ok());
    QCOMPARE(request(QByteArrayLiteral("GET"), QStringLiteral("/v1/posts/%1").arg(hiddenPostId), bob->token).status, 404);
    QCOMPARE(request(QByteArrayLiteral("GET"), QStringLiteral("/v1/posts/%1").arg(hiddenPostId), alice->token).status, 404);
    const HttpResponse bobAfterRetract = request(QByteArrayLiteral("GET"), QStringLiteral("/v1/posts/received?limit=50"), bob->token);
    const HttpResponse aliceAfterRetract = request(QByteArrayLiteral("GET"), QStringLiteral("/v1/posts/sent?limit=50"), alice->token);
    QVERIFY(!containsId(bobAfterRetract, hiddenPostId));
    QVERIFY(!containsId(aliceAfterRetract, hiddenPostId));

    const HttpResponse remove = request(
        QByteArrayLiteral("DELETE"),
        QStringLiteral("/v1/friendships/%1").arg(bob->id),
        alice->token);
    QCOMPARE(remove.status, 204);
    QCOMPARE(sendNote(alice->token, QByteArrayLiteral("b21c2d8a-4b3e-4f5a-9c7d-1e2f3a4b5c6d"), bob->id, QStringLiteral("After unfriend.")).status, 403);
}

void IdentityRelationshipTests::wallQueriesAndPagination() {
    const auto alice = bootstrapUser(QStringLiteral("wall-alice"), QStringLiteral("Wall Alice"));
    const auto bob = bootstrapUser(QStringLiteral("wall-bob"), QStringLiteral("Wall Bob"));
    QVERIFY(alice.has_value());
    QVERIFY(bob.has_value());
    QVERIFY(makeFriends(*alice, *bob));

    for (int index = 1; index <= 51; ++index) {
        const HttpResponse response = sendNote(
            alice->token,
            uuidForIndex(index).toLatin1(),
            bob->id,
            QStringLiteral("note-%1").arg(index));
        QCOMPARE(response.status, 201);
    }

    QString dbError;
    PgConnection connection = PgConnection::open(databaseUrl_, &dbError);
    QVERIFY2(connection.isOpen(), qPrintable(dbError));

    const auto expectedIds = [&]() {
        PgResult result = connection.execParams(
            QByteArrayLiteral("SELECT id::text FROM posts WHERE sender_id = $1::uuid AND recipient_id = $2::uuid ORDER BY created_at DESC, id DESC"),
            {alice->id.toUtf8(), bob->id.toUtf8()});
        QStringList ids;
        if (result.ok()) {
            for (int row = 0; row < result.rows(); ++row) {
                ids.append(result.value(row, 0));
            }
        }
        return ids;
    };
    const auto pageIds = [](const HttpResponse& response) {
        QStringList ids;
        for (const QJsonValue& value : response.json.value(QStringLiteral("items")).toArray()) {
            ids.append(value.toObject().value(QStringLiteral("id")).toString());
        }
        return ids;
    };
    const auto fetchPage = [&](const QString& path, const QByteArray& token) {
        return request(QByteArrayLiteral("GET"), path, token);
    };

    QVERIFY(connection.execParams(QByteArrayLiteral("UPDATE posts SET created_at = now() - interval '1 minute' WHERE sender_id = $1::uuid"),
                                  {alice->id.toUtf8()}).ok());
    const QStringList expectedOriginal = expectedIds();
    QCOMPARE(expectedOriginal.size(), 51);
    const auto sent = fetchPage(QStringLiteral("/v1/posts/sent?limit=50"), alice->token);
    QCOMPARE(sent.status, 200);
    QCOMPARE(pageIds(sent), expectedOriginal.mid(0, 50));
    const auto sentCursor = QUrl::toPercentEncoding(sent.json.value("nextCursor").toString());
    QVERIFY(!sentCursor.isEmpty());
    QCOMPARE(fetchPage(QStringLiteral("/v1/posts/sent?limit=51"), alice->token).status, 400);
    const auto maximum = fetchPage(QStringLiteral("/v1/posts/received?limit=50"), bob->token);
    QCOMPARE(maximum.status, 200);
    QCOMPARE(pageIds(maximum), expectedOriginal.mid(0, 50));

    const HttpResponse firstPage = fetchPage(QStringLiteral("/v1/posts/received?limit=10"), bob->token);
    QCOMPARE(firstPage.status, 200);
    QCOMPARE(firstPage.json.value(QStringLiteral("items")).toArray().size(), 10);
    QVERIFY(firstPage.json.value(QStringLiteral("nextCursor")).isString());
    const QString firstCursor = firstPage.json.value(QStringLiteral("nextCursor")).toString();
    QCOMPARE(pageIds(firstPage), expectedOriginal.mid(0, 10));
    const QJsonObject firstPreview = firstPage.json.value(QStringLiteral("items")).toArray().at(0).toObject();
    QCOMPARE(firstPreview.value(QStringLiteral("sender")).toObject().value(QStringLiteral("id")).toString(), alice->id);
    QVERIFY(firstPreview.value(QStringLiteral("media")).isNull());
    QVERIFY(!firstPreview.value(QStringLiteral("notePreview")).toString().isEmpty());

    const HttpResponse inserted = sendNote(
        alice->token,
        uuidForIndex(52).toLatin1(),
        bob->id,
        QStringLiteral("note-52"));
    QCOMPARE(inserted.status, 201);
    const QString insertedId = inserted.json.value(QStringLiteral("id")).toString();
    const auto sentEnd = fetchPage(QStringLiteral("/v1/posts/sent?limit=50&cursor=%1").arg(QString::fromLatin1(sentCursor)), alice->token);
    QCOMPARE(sentEnd.status, 200);
    QCOMPARE(pageIds(sent) + pageIds(sentEnd), expectedOriginal);
    QVERIFY(sentEnd.json.value("nextCursor").isNull());

    QStringList collected = pageIds(firstPage);
    QString cursor = firstCursor;
    while (!cursor.isEmpty()) {
        QVERIFY(collected.size() < expectedOriginal.size());
        const QString path = QStringLiteral("/v1/posts/received?limit=10&cursor=%1").arg(QString::fromLatin1(QUrl::toPercentEncoding(cursor)));
        const HttpResponse page = fetchPage(path, bob->token);
        QCOMPARE(page.status, 200);
        QVERIFY(!pageIds(page).isEmpty());
        collected.append(pageIds(page));
        const QJsonValue next = page.json.value(QStringLiteral("nextCursor"));
        cursor = next.isString() ? next.toString() : QString();
    }
    QCOMPARE(collected, expectedOriginal);

    const QStringList expectedAll = expectedIds();
    QCOMPARE(expectedAll.size(), 52);
    QCOMPARE(expectedAll.first(), insertedId);
    const auto refreshed = fetchPage(QStringLiteral("/v1/posts/sent"), alice->token);
    QCOMPARE(refreshed.status, 200);
    QCOMPARE(pageIds(refreshed), expectedAll.mid(0, 24));

    const HttpResponse defaultFirst = fetchPage(QStringLiteral("/v1/posts/received"), bob->token);
    QCOMPARE(defaultFirst.status, 200);
    QCOMPARE(defaultFirst.json.value(QStringLiteral("items")).toArray().size(), 24);
    QVERIFY(defaultFirst.json.value(QStringLiteral("nextCursor")).isString());
    const HttpResponse defaultSecond = fetchPage(
        QStringLiteral("/v1/posts/received?cursor=%1")
            .arg(QString::fromLatin1(QUrl::toPercentEncoding(defaultFirst.json.value(QStringLiteral("nextCursor")).toString()))),
        bob->token);
    QCOMPARE(defaultSecond.status, 200);
    QStringList allCollected = pageIds(defaultFirst);
    allCollected.append(pageIds(defaultSecond));
    QCOMPARE(allCollected.size(), 48);
    const auto lastCursor = QUrl::toPercentEncoding(defaultSecond.json.value("nextCursor").toString());
    QVERIFY(!lastCursor.isEmpty());
    const auto last = fetchPage(QStringLiteral("/v1/posts/received?cursor=%1").arg(QString::fromLatin1(lastCursor)), bob->token);
    QCOMPARE(last.status, 200);
    allCollected.append(pageIds(last));
    QCOMPARE(allCollected, expectedAll);
    QVERIFY(last.json.value(QStringLiteral("nextCursor")).isNull());

    const HttpResponse sentFirst = fetchPage(QStringLiteral("/v1/posts/sent?limit=10"), alice->token);
    QCOMPARE(sentFirst.status, 200);
    QCOMPARE(pageIds(sentFirst), expectedAll.mid(0, 10));
    const QJsonObject sentPreview = sentFirst.json.value(QStringLiteral("items")).toArray().at(0).toObject();
    QCOMPARE(sentPreview.value(QStringLiteral("recipient")).toObject().value(QStringLiteral("id")).toString(), bob->id);

    const HttpResponse wrongList = fetchPage(
        QStringLiteral("/v1/posts/sent?limit=10&cursor=%1").arg(QString::fromLatin1(QUrl::toPercentEncoding(firstCursor))),
        bob->token);
    QCOMPARE(wrongList.status, 400);
    QCOMPARE(wrongList.json.value(QStringLiteral("code")).toString(), QStringLiteral("invalid_cursor"));

    QByteArray tamperedCursor = firstCursor.toLatin1();
    tamperedCursor[tamperedCursor.size() - 1] = tamperedCursor.at(tamperedCursor.size() - 1) == 'A' ? 'B' : 'A';
    const HttpResponse tampered = fetchPage(
        QStringLiteral("/v1/posts/received?limit=10&cursor=%1").arg(QString::fromLatin1(QUrl::toPercentEncoding(QString::fromLatin1(tamperedCursor)))),
        bob->token);
    QCOMPARE(tampered.status, 400);
    QCOMPARE(tampered.json.value(QStringLiteral("code")).toString(), QStringLiteral("invalid_cursor"));

    const HttpResponse wrongAccount = fetchPage(
        QStringLiteral("/v1/posts/received?limit=10&cursor=%1").arg(QString::fromLatin1(QUrl::toPercentEncoding(firstCursor))),
        alice->token);
    QCOMPARE(wrongAccount.status, 400);
    QCOMPARE(wrongAccount.json.value(QStringLiteral("code")).toString(), QStringLiteral("invalid_cursor"));

    QCOMPARE(fetchPage(QStringLiteral("/v1/posts/received?cursor=invalid"), bob->token).status, 400);
    QCOMPARE(fetchPage(QStringLiteral("/v1/posts/received?limit=0"), bob->token).status, 400);
    QCOMPARE(fetchPage(QStringLiteral("/v1/posts/received?limit=51"), bob->token).status, 400);

    const HttpResponse block = requestJson(
        QByteArrayLiteral("POST"),
        QStringLiteral("/v1/blocks"),
        alice->token,
        QJsonObject{{QStringLiteral("accountId"), bob->id}});
    QCOMPARE(block.status, 204);
    const HttpResponse blockedReceived = fetchPage(QStringLiteral("/v1/posts/received"), bob->token);
    QCOMPARE(blockedReceived.status, 200);
    QCOMPARE(blockedReceived.json.value(QStringLiteral("items")).toArray().size(), 0);
    const HttpResponse blockedSent = fetchPage(QStringLiteral("/v1/posts/sent"), alice->token);
    QCOMPARE(blockedSent.status, 200);
    QCOMPARE(blockedSent.json.value(QStringLiteral("items")).toArray().size(), 0);
    QCOMPARE(request(QByteArrayLiteral("GET"), QStringLiteral("/v1/posts/%1").arg(insertedId), bob->token).status, 404);
    QCOMPARE(request(QByteArrayLiteral("GET"), QStringLiteral("/v1/posts/%1").arg(insertedId), alice->token).status, 404);
    const HttpResponse unblock = request(
        QByteArrayLiteral("DELETE"),
        QStringLiteral("/v1/blocks/%1").arg(bob->id),
        alice->token);
    QCOMPARE(unblock.status, 204);
    const HttpResponse unblockedSent = fetchPage(QStringLiteral("/v1/posts/sent"), alice->token);
    QCOMPARE(unblockedSent.status, 200);
    QCOMPARE(unblockedSent.json.value(QStringLiteral("items")).toArray().size(), 24);
}

void IdentityRelationshipTests::mediaProcessingAndStorage() {
    const auto alice = bootstrapUser(QStringLiteral("media-alice"), QStringLiteral("Media Alice"));
    const auto bob = bootstrapUser(QStringLiteral("media-bob"), QStringLiteral("Media Bob"));
    const auto carol = bootstrapUser(QStringLiteral("media-carol"), QStringLiteral("Media Carol"));
    QVERIFY(alice.has_value());
    QVERIFY(bob.has_value());
    QVERIFY(carol.has_value());
    QVERIFY(makeFriends(*alice, *bob));

    QString dbError;
    PgConnection connection = PgConnection::open(databaseUrl_, &dbError);
    QVERIFY2(connection.isOpen(), qPrintable(dbError));

    const QByteArray jpeg = makeImageBytes(QByteArrayLiteral("jpeg"), 8, 6, Qt::red);
    QVERIFY(!jpeg.isEmpty());
    const QByteArray jpegKey = QByteArrayLiteral("a31c2d8a-4b3e-4f5a-9c7d-1e2f3a4b5c6d");
    const HttpResponse jpegResponse = sendMedia(
        alice->token, jpegKey, bob->id, QStringLiteral("JPEG note"), true, jpeg, QByteArrayLiteral("image/jpeg"));
    QCOMPARE(jpegResponse.status, 201);
    const QString jpegPostId = jpegResponse.json.value(QStringLiteral("id")).toString();
    const auto retry = sendMedia(alice->token, jpegKey, bob->id, "JPEG note", true, jpeg, "image/jpeg");
    QCOMPARE(retry.status, 200);
    QCOMPARE(retry.idempotencyReplayed, QByteArrayLiteral("true"));
    QCOMPARE(retry.location, jpegResponse.location);
    QCOMPARE(retry.json, jpegResponse.json);
    const QJsonObject jpegMedia = jpegResponse.json.value(QStringLiteral("media")).toObject();
    QCOMPARE(jpegMedia.value(QStringLiteral("kind")).toString(), QStringLiteral("jpeg"));
    QCOMPARE(jpegMedia.value(QStringLiteral("contentType")).toString(), QStringLiteral("image/jpeg"));
    QVERIFY(jpegMedia.value(QStringLiteral("sizeBytes")).toInt() > 0);
    QCOMPARE(jpegMedia.value(QStringLiteral("width")).toInt(), 8);
    QCOMPARE(jpegMedia.value(QStringLiteral("height")).toInt(), 6);
    QCOMPARE(jpegMedia.value(QStringLiteral("frameCount")).toInt(), 1);
    QCOMPARE(jpegMedia.value(QStringLiteral("previewPath")).toString(), QStringLiteral("/v1/posts/%1/preview").arg(jpegPostId));
    QCOMPARE(jpegMedia.value(QStringLiteral("mediaPath")).toString(), QStringLiteral("/v1/posts/%1/media").arg(jpegPostId));

    const HttpResponse jpegPreview = request(
        QByteArrayLiteral("GET"), QStringLiteral("/v1/posts/%1/preview").arg(jpegPostId), alice->token);
    QCOMPARE(jpegPreview.status, 200);
    QVERIFY(jpegPreview.contentType.startsWith(QByteArrayLiteral("image/jpeg")));
    QVERIFY(jpegPreview.raw.startsWith(QByteArrayLiteral("\xFF\xD8")));
    QCOMPARE(jpegPreview.cacheControl, QByteArrayLiteral("private, no-store"));
    QCOMPARE(jpegPreview.xContentTypeOptions, QByteArrayLiteral("nosniff"));

    const HttpResponse jpegMediaResponse = request(
        QByteArrayLiteral("GET"), QStringLiteral("/v1/posts/%1/media").arg(jpegPostId), bob->token);
    QCOMPARE(jpegMediaResponse.status, 200);
    QVERIFY(jpegMediaResponse.contentType.startsWith(QByteArrayLiteral("image/jpeg")));
    QCOMPARE(jpegMediaResponse.raw.size(), jpegMedia.value(QStringLiteral("sizeBytes")).toInt());
    QVERIFY(!jpegMediaResponse.raw.contains("storage_key"));
    QCOMPARE(jpegMediaResponse.cacheControl, QByteArrayLiteral("private, no-store"));
    QCOMPARE(jpegMediaResponse.xContentTypeOptions, QByteArrayLiteral("nosniff"));

    const HttpResponse thirdPreview = request(
        QByteArrayLiteral("GET"), QStringLiteral("/v1/posts/%1/preview").arg(jpegPostId), carol->token);
    QCOMPARE(thirdPreview.status, 404);
    QCOMPARE(thirdPreview.json.value(QStringLiteral("code")).toString(), QStringLiteral("post_not_found"));
    const HttpResponse thirdMedia = request(
        QByteArrayLiteral("GET"), QStringLiteral("/v1/posts/%1/media").arg(jpegPostId), carol->token);
    QCOMPARE(thirdMedia.status, 404);
    QCOMPARE(thirdMedia.raw, thirdPreview.raw);

    const QByteArray png = makeImageBytes(QByteArrayLiteral("png"), 10, 4, Qt::blue);
    QVERIFY(!png.isEmpty());
    const HttpResponse pngResponse = sendMedia(
        alice->token,
        QByteArrayLiteral("b31c2d8a-4b3e-4f5a-9c7d-1e2f3a4b5c6d"),
        bob->id,
        QString(),
        false,
        png,
        QByteArrayLiteral("image/png"));
    QCOMPARE(pngResponse.status, 201);
    QVERIFY(pngResponse.json.value(QStringLiteral("note")).isNull());
    const QString pngPostId = pngResponse.json.value(QStringLiteral("id")).toString();
    const QJsonObject pngMedia = pngResponse.json.value(QStringLiteral("media")).toObject();
    QCOMPARE(pngMedia.value(QStringLiteral("kind")).toString(), QStringLiteral("png"));
    QCOMPARE(pngMedia.value(QStringLiteral("contentType")).toString(), QStringLiteral("image/png"));
    QCOMPARE(pngMedia.value(QStringLiteral("width")).toInt(), 10);
    QCOMPARE(pngMedia.value(QStringLiteral("height")).toInt(), 4);
    QCOMPARE(pngMedia.value(QStringLiteral("frameCount")).toInt(), 1);
    const HttpResponse pngMediaResponse = request(
        QByteArrayLiteral("GET"), QStringLiteral("/v1/posts/%1/media").arg(pngPostId), alice->token);
    QCOMPARE(pngMediaResponse.status, 200);
    QVERIFY(pngMediaResponse.contentType.startsWith(QByteArrayLiteral("image/png")));
    QVERIFY(pngMediaResponse.raw.startsWith(QByteArrayLiteral("\x89PNG")));

    const QByteArray gif = makeGifBytes(true, true);
    QVERIFY(!gif.isEmpty());
    {
        QBuffer gifBuffer;
        gifBuffer.setData(gif);
        QVERIFY(gifBuffer.open(QIODevice::ReadOnly));
        QImageReader gifReader(&gifBuffer, QByteArrayLiteral("gif"));
        QCOMPARE(gifReader.imageCount(), 2);
    }
    const HttpResponse gifResponse = sendMedia(
        alice->token,
        QByteArrayLiteral("c31c2d8a-4b3e-4f5a-9c7d-1e2f3a4b5c6d"),
        bob->id,
        QStringLiteral("Animated"),
        true,
        gif,
        QByteArrayLiteral("image/gif"));
    QCOMPARE(gifResponse.status, 201);
    const QString gifPostId = gifResponse.json.value(QStringLiteral("id")).toString();
    const QJsonObject gifMedia = gifResponse.json.value(QStringLiteral("media")).toObject();
    QCOMPARE(gifMedia.value(QStringLiteral("kind")).toString(), QStringLiteral("gif"));
    QCOMPARE(gifMedia.value(QStringLiteral("frameCount")).toInt(), 2);
    const HttpResponse gifMediaResponse = request(
        QByteArrayLiteral("GET"), QStringLiteral("/v1/posts/%1/media").arg(gifPostId), bob->token);
    QCOMPARE(gifMediaResponse.status, 200);
    QVERIFY(gifMediaResponse.contentType.startsWith(QByteArrayLiteral("image/gif")));
    QVERIFY(!gifMediaResponse.raw.contains("hello"));
    QVERIFY(gifMediaResponse.raw.size() < gif.size());
    {
        QBuffer gifBuffer;
        gifBuffer.setData(gifMediaResponse.raw);
        QVERIFY(gifBuffer.open(QIODevice::ReadOnly));
        QImageReader gifReader(&gifBuffer, QByteArrayLiteral("gif"));
        QVERIFY(gifReader.canRead());
        QCOMPARE(gifReader.imageCount(), 2);
        const QImage firstFrame = gifReader.read();
        QVERIFY(!firstFrame.isNull());
    }
    const HttpResponse gifPreview = request(
        QByteArrayLiteral("GET"), QStringLiteral("/v1/posts/%1/preview").arg(gifPostId), alice->token);
    QCOMPARE(gifPreview.status, 200);
    QVERIFY(gifPreview.contentType.startsWith(QByteArrayLiteral("image/jpeg")));

    // Valid JPEG comment segments fill the upload exactly, without trailing garbage.
    QByteArray exact = jpeg.left(2);
    int remaining = 10485760 - jpeg.size();
    while (remaining > 0) {
        const int segment = remaining > 65537 ? 65530 : remaining;
        exact += QByteArrayLiteral("\xff\xfe");
        exact += char((segment - 2) >> 8);
        exact += char(segment - 2);
        exact += QByteArray(segment - 4, 'x');
        remaining -= segment;
    }
    exact += jpeg.mid(2);
    QCOMPARE(exact.size(), 10485760);
    QCOMPARE(sendMedia(alice->token, uuidForIndex(1).toLatin1(), bob->id, {}, false, exact, "image/jpeg").status, 201);
    QCOMPARE(sendMedia(alice->token, uuidForIndex(2).toLatin1(), bob->id, {}, false, gif, "image/gif").status, 201);
    QCOMPARE(sendMedia(alice->token, uuidForIndex(3).toLatin1(), bob->id, "caption", true, png, "image/png").status, 201);
    const auto changed = sendMedia(alice->token, jpegKey, bob->id, "JPEG note", true,
                                   makeImageBytes("jpeg", 8, 6, Qt::blue), "image/jpeg");
    QCOMPARE(changed.status, 409);
    QCOMPARE(changed.json.value("code").toString(), QStringLiteral("idempotency_conflict"));

    const auto scalar = [&](const QByteArray& sql, const std::vector<PgParam>& params = {}) {
        PgResult result = connection.execParams(sql, params);
        if (!result.ok() || result.rows() != 1) {
            return QString();
        }
        return result.value(0, 0);
    };
    const int filesBefore = QDir(mediaDir_.path()).entryList(QDir::Files).size();
    const QString postsBefore = scalar(QByteArrayLiteral("SELECT count(*)::text FROM posts"));
    const QString mediaBefore = scalar(QByteArrayLiteral("SELECT count(*)::text FROM media"));

    const HttpResponse malformed = sendMedia(
        alice->token,
        QByteArrayLiteral("d31c2d8a-4b3e-4f5a-9c7d-1e2f3a4b5c6d"),
        bob->id,
        QStringLiteral("bad"),
        true,
        QByteArrayLiteral("not an image"),
        QByteArrayLiteral("image/jpeg"));
    QCOMPARE(malformed.status, 422);
    QCOMPARE(malformed.json.value(QStringLiteral("code")).toString(), QStringLiteral("invalid_media"));

    const HttpResponse mismatch = sendMedia(
        alice->token,
        QByteArrayLiteral("e31c2d8a-4b3e-4f5a-9c7d-1e2f3a4b5c6d"),
        bob->id,
        QStringLiteral("mismatch"),
        true,
        jpeg,
        QByteArrayLiteral("image/png"));
    QCOMPARE(mismatch.status, 422);
    QCOMPARE(mismatch.json.value(QStringLiteral("code")).toString(), QStringLiteral("invalid_media"));

    const HttpResponse unsupported = sendMedia(
        alice->token,
        QByteArrayLiteral("f31c2d8a-4b3e-4f5a-9c7d-1e2f3a4b5c6d"),
        bob->id,
        QStringLiteral("unsupported"),
        true,
        jpeg,
        QByteArrayLiteral("image/webp"));
    QCOMPARE(unsupported.status, 415);
    QCOMPARE(unsupported.json.value(QStringLiteral("code")).toString(), QStringLiteral("unsupported_media"));

    const HttpResponse singleFrameGif = sendMedia(
        alice->token,
        QByteArrayLiteral("a41c2d8a-4b3e-4f5a-9c7d-1e2f3a4b5c6d"),
        bob->id,
        QStringLiteral("one frame"),
        true,
        makeGifBytes(false, false),
        QByteArrayLiteral("image/gif"));
    QCOMPARE(singleFrameGif.status, 422);
    QCOMPARE(singleFrameGif.json.value(QStringLiteral("code")).toString(), QStringLiteral("invalid_media"));

    const HttpResponse oversizedHeader = sendMedia(
        alice->token,
        QByteArrayLiteral("b41c2d8a-4b3e-4f5a-9c7d-1e2f3a4b5c6d"),
        bob->id,
        QStringLiteral("huge"),
        true,
        makeOversizedPngHeader(10000, 10000),
        QByteArrayLiteral("image/png"));
    QCOMPARE(oversizedHeader.status, 422);
    QCOMPARE(oversizedHeader.json.value(QStringLiteral("code")).toString(), QStringLiteral("invalid_media"));

    const HttpResponse oversizedRaw = sendMedia(
        alice->token,
        QByteArrayLiteral("c41c2d8a-4b3e-4f5a-9c7d-1e2f3a4b5c6d"),
        bob->id,
        QStringLiteral("too big"),
        true,
        exact + 'x',
        QByteArrayLiteral("image/jpeg"));
    QCOMPARE(oversizedRaw.status, 413);
    QCOMPARE(oversizedRaw.json.value(QStringLiteral("code")).toString(), QStringLiteral("attachment_too_large"));

    const HttpResponse blankNoteWithAttachment = sendMedia(
        alice->token,
        QByteArrayLiteral("d41c2d8a-4b3e-4f5a-9c7d-1e2f3a4b5c6d"),
        bob->id,
        QStringLiteral("   "),
        true,
        jpeg,
        QByteArrayLiteral("image/jpeg"));
    QCOMPARE(blankNoteWithAttachment.status, 400);

    QCOMPARE(scalar(QByteArrayLiteral("SELECT count(*)::text FROM posts")), postsBefore);
    QCOMPARE(scalar(QByteArrayLiteral("SELECT count(*)::text FROM media")), mediaBefore);
    QCOMPARE(QDir(mediaDir_.path()).entryList(QDir::Files).size(), filesBefore);

    const HttpResponse noteOnly = sendNote(
        alice->token,
        QByteArrayLiteral("e41c2d8a-4b3e-4f5a-9c7d-1e2f3a4b5c6d"),
        bob->id,
        QStringLiteral("No media"));
    QCOMPARE(noteOnly.status, 201);
    const QString noteOnlyId = noteOnly.json.value(QStringLiteral("id")).toString();
    const HttpResponse notePreview = request(
        QByteArrayLiteral("GET"), QStringLiteral("/v1/posts/%1/preview").arg(noteOnlyId), alice->token);
    QCOMPARE(notePreview.status, 404);
    QCOMPARE(notePreview.json.value(QStringLiteral("code")).toString(), QStringLiteral("post_not_found"));
    const HttpResponse noteMedia = request(
        QByteArrayLiteral("GET"), QStringLiteral("/v1/posts/%1/media").arg(noteOnlyId), alice->token);
    QCOMPARE(noteMedia.status, 404);

    const auto storageAlice = bootstrapUser(QStringLiteral("storage-alice"), QStringLiteral("Storage Alice"));
    const auto storageBob = bootstrapUser(QStringLiteral("storage-bob"), QStringLiteral("Storage Bob"));
    QVERIFY(storageAlice.has_value());
    QVERIFY(storageBob.has_value());
    QVERIFY(makeFriends(*storageAlice, *storageBob));

    const QString badRootPath = mediaDir_.filePath(QStringLiteral("blocked-root"));
    {
        QFile badFile(badRootPath);
        QVERIFY(badFile.open(QIODevice::WriteOnly));
        QVERIFY(badFile.write("not a directory") > 0);
        badFile.close();
    }
    Api badApi(
        databaseUrl_,
        QString::fromLatin1(kServerUrl),
        QByteArrayLiteral("server-test-cursor-secret-0123456789"),
        badRootPath);
    QHttpServer badServer;
    QVERIFY(badApi.registerRoutes(badServer));
    auto* badTcpServer = new QTcpServer();
    QVERIFY(badTcpServer->listen(QHostAddress::LocalHost, 0));
    QVERIFY(badServer.bind(badTcpServer));
    const quint16 mainPort = port_;
    port_ = badTcpServer->serverPort();
    const QString mediaCountBeforeFailure = scalar(QByteArrayLiteral("SELECT count(*)::text FROM media"));
    const HttpResponse storageFailure = sendMedia(
        storageAlice->token,
        QByteArrayLiteral("f41c2d8a-4b3e-4f5a-9c7d-1e2f3a4b5c6d"),
        storageBob->id,
        QStringLiteral("Storage failure"),
        true,
        jpeg,
        QByteArrayLiteral("image/jpeg"));
    port_ = mainPort;
    QCOMPARE(storageFailure.status, 500);
    QCOMPARE(storageFailure.json.value(QStringLiteral("code")).toString(), QStringLiteral("internal_error"));
    QCOMPARE(scalar(QByteArrayLiteral("SELECT count(*)::text FROM media")), mediaCountBeforeFailure);
    QCOMPARE(scalar(
        QByteArrayLiteral("SELECT count(*)::text FROM posts WHERE sender_id = $1::uuid AND idempotency_key = $2::uuid"),
        {storageAlice->id.toUtf8(), QByteArrayLiteral("f41c2d8a-4b3e-4f5a-9c7d-1e2f3a4b5c6d")}),
        QStringLiteral("0"));
}

void IdentityRelationshipTests::locationMetadata_data() {
    QTest::addColumn<QByteArray>("format");
    for (const auto* name : {"jpeg", "png"}) QTest::newRow(name) << QByteArray(name);
}

void IdentityRelationshipTests::locationMetadata() {
    QFETCH(QByteArray, format);
    const auto alice = bootstrapUser("location-a-" + QString::fromLatin1(format), "Alice");
    const auto bob = bootstrapUser("location-b-" + QString::fromLatin1(format), "Bob");
    QVERIFY(alice && bob && makeFriends(*alice, *bob));
    const auto image = makeImageBytes(format, 8, 6, Qt::blue, true);
    QVERIFY(image.contains("SyntheticLocationMarker"));
    const auto post = sendMedia(alice->token, uuidForIndex(1).toLatin1(), bob->id, {}, false, image, "image/" + format);
    QCOMPARE(post.status, 201);
    for (const auto* suffix : {"/media", "/preview"}) {
        const auto result = request("GET", "/v1/posts/" + post.json.value("id").toString() + suffix, bob->token);
        QCOMPARE(result.status, 200);
        QBuffer buffer;
        buffer.setData(result.raw);
        QVERIFY(buffer.open(QIODevice::ReadOnly));
        QImageReader reader(&buffer);
        const auto decoded = reader.read();
        QVERIFY(!decoded.isNull());
        QVERIFY2(!result.raw.contains("SyntheticLocationMarker") && !decoded.text().contains("SyntheticLocationMarker"), suffix);
    }
}

void IdentityRelationshipTests::deletionAndCleanup() {
    QString dbError;
    PgConnection connection = PgConnection::open(databaseUrl_, &dbError);
    QVERIFY2(connection.isOpen(), qPrintable(dbError));
    const auto scalar = [&](const QByteArray& sql, const std::vector<PgParam>& params = {}) {
        PgResult result = connection.execParams(sql, params);
        if (!result.ok() || result.rows() != 1) {
            return QString();
        }
        return result.value(0, 0);
    };
    const QByteArray jpeg = makeImageBytes(QByteArrayLiteral("jpeg"), 4, 4, Qt::green);
    QVERIFY(!jpeg.isEmpty());

    const auto hideAlice = bootstrapUser(QStringLiteral("hide-alice"), QStringLiteral("Hide Alice"));
    const auto hideBob = bootstrapUser(QStringLiteral("hide-bob"), QStringLiteral("Hide Bob"));
    const auto hideCarol = bootstrapUser(QStringLiteral("hide-carol"), QStringLiteral("Hide Carol"));
    QVERIFY(hideAlice.has_value());
    QVERIFY(hideBob.has_value());
    QVERIFY(hideCarol.has_value());
    QVERIFY(makeFriends(*hideAlice, *hideBob));

    const HttpResponse hiddenCandidate = sendMedia(
        hideAlice->token,
        QByteArrayLiteral("a51c2d8a-4b3e-4f5a-9c7d-1e2f3a4b5c6d"),
        hideBob->id,
        QStringLiteral("Hide me"),
        true,
        jpeg,
        QByteArrayLiteral("image/jpeg"));
    QCOMPARE(hiddenCandidate.status, 201);
    const QString hidePostId = hiddenCandidate.json.value(QStringLiteral("id")).toString();
    PgResult hideKeys = connection.execParams(
        QByteArrayLiteral("SELECT m.storage_key, m.preview_storage_key, m.id::text FROM posts p JOIN media m ON m.id = p.media_id WHERE p.id = $1::uuid"),
        {hidePostId.toUtf8()});
    QVERIFY(hideKeys.ok());
    QCOMPARE(hideKeys.rows(), 1);
    const QString hideStorageKey = hideKeys.value(0, 0);
    const QString hidePreviewKey = hideKeys.value(0, 1);
    const QString hideMediaId = hideKeys.value(0, 2);
    const QString hideStoragePath = mediaDir_.filePath(hideStorageKey);
    const QString hidePreviewPath = mediaDir_.filePath(hidePreviewKey);
    QVERIFY(QFile::exists(hideStoragePath));
    QVERIFY(QFile::exists(hidePreviewPath));

    const HttpResponse hide = request(
        QByteArrayLiteral("POST"), QStringLiteral("/v1/posts/%1/hide").arg(hidePostId), hideBob->token);
    QCOMPARE(hide.status, 204);
    QCOMPARE(request(QByteArrayLiteral("POST"), QStringLiteral("/v1/posts/%1/hide").arg(hidePostId), hideBob->token).status, 204);
    QCOMPARE(request(QByteArrayLiteral("GET"), QStringLiteral("/v1/posts/%1").arg(hidePostId), hideBob->token).status, 404);
    QCOMPARE(request(QByteArrayLiteral("GET"), QStringLiteral("/v1/posts/%1/preview").arg(hidePostId), hideBob->token).status, 404);
    QCOMPARE(request(QByteArrayLiteral("GET"), QStringLiteral("/v1/posts/%1/media").arg(hidePostId), hideBob->token).status, 404);
    QCOMPARE(request(QByteArrayLiteral("GET"), QStringLiteral("/v1/posts/%1").arg(hidePostId), hideAlice->token).status, 200);
    QCOMPARE(request(QByteArrayLiteral("GET"), QStringLiteral("/v1/posts/%1/media").arg(hidePostId), hideAlice->token).status, 200);
    QCOMPARE(request(QByteArrayLiteral("POST"), QStringLiteral("/v1/posts/%1/hide").arg(hidePostId), hideAlice->token).status, 404);
    QCOMPARE(request(QByteArrayLiteral("POST"), QStringLiteral("/v1/posts/%1/hide").arg(hidePostId), hideCarol->token).status, 404);
    QVERIFY(QFile::exists(hideStoragePath));
    QVERIFY(QFile::exists(hidePreviewPath));
    QCOMPARE(scalar(QByteArrayLiteral("SELECT (purged_at IS NULL)::text FROM media WHERE id = $1::uuid"), {hideMediaId.toUtf8()}), QStringLiteral("true"));
    QCOMPARE(scalar(QByteArrayLiteral("SELECT count(*)::text FROM media_purge_jobs WHERE media_id = $1::uuid"), {hideMediaId.toUtf8()}), QStringLiteral("0"));

    const HttpResponse retract = request(
        QByteArrayLiteral("POST"), QStringLiteral("/v1/posts/%1/retract").arg(hidePostId), hideAlice->token);
    QCOMPARE(retract.status, 204);
    QCOMPARE(request(QByteArrayLiteral("POST"), QStringLiteral("/v1/posts/%1/retract").arg(hidePostId), hideAlice->token).status, 204);
    QCOMPARE(request(QByteArrayLiteral("POST"), QStringLiteral("/v1/posts/%1/retract").arg(hidePostId), hideBob->token).status, 404);
    QCOMPARE(request(QByteArrayLiteral("POST"), QStringLiteral("/v1/posts/%1/retract").arg(hidePostId), hideCarol->token).status, 404);
    QCOMPARE(request(QByteArrayLiteral("GET"), QStringLiteral("/v1/posts/%1").arg(hidePostId), hideAlice->token).status, 404);
    QCOMPARE(request(QByteArrayLiteral("GET"), QStringLiteral("/v1/posts/%1").arg(hidePostId), hideBob->token).status, 404);
    QVERIFY(!scalar(QByteArrayLiteral("SELECT (retracted_at IS NULL)::text FROM posts WHERE id = $1::uuid"), {hidePostId.toUtf8()}).isEmpty());
    QCOMPARE(scalar(QByteArrayLiteral("SELECT (retracted_at IS NULL)::text FROM posts WHERE id = $1::uuid"), {hidePostId.toUtf8()}), QStringLiteral("false"));
    QCOMPARE(scalar(QByteArrayLiteral("SELECT (purge_requested_at IS NOT NULL)::text FROM media WHERE id = $1::uuid"), {hideMediaId.toUtf8()}), QStringLiteral("true"));
    QCOMPARE(scalar(QByteArrayLiteral("SELECT count(*)::text FROM media_purge_jobs WHERE media_id = $1::uuid AND reason = 'retracted' AND completed_at IS NULL"), {hideMediaId.toUtf8()}), QStringLiteral("1"));
    QVERIFY(QFile::exists(hideStoragePath));

    CleanupSummary retractCleanup;
    QString cleanupError;
    MediaStorage storage(mediaDir_.path());
    QVERIFY2(runCleanup(connection, storage, &retractCleanup, &cleanupError), qPrintable(cleanupError));
    QVERIFY(retractCleanup.jobsCompleted >= 1);
    QVERIFY(!QFile::exists(hideStoragePath));
    QVERIFY(!QFile::exists(hidePreviewPath));
    QCOMPARE(scalar(QByteArrayLiteral("SELECT (purged_at IS NOT NULL)::text FROM media WHERE id = $1::uuid"), {hideMediaId.toUtf8()}), QStringLiteral("true"));
    QCOMPARE(scalar(QByteArrayLiteral("SELECT count(*)::text FROM media_purge_jobs WHERE media_id = $1::uuid AND completed_at IS NOT NULL"), {hideMediaId.toUtf8()}), QStringLiteral("1"));
    QCOMPARE(request(QByteArrayLiteral("POST"), QStringLiteral("/v1/posts/%1/retract").arg(hidePostId), hideAlice->token).status, 204);
    CleanupSummary cleanupAgain;
    QVERIFY2(runCleanup(connection, storage, &cleanupAgain, &cleanupError), qPrintable(cleanupError));
    QCOMPARE(cleanupAgain.jobsCompleted, 0);
    QCOMPARE(scalar("SELECT count(*) FROM media_purge_jobs WHERE media_id = $1 AND completed_at <= due_at", {hideMediaId.toUtf8()}), QStringLiteral("1"));

    const auto delAlice = bootstrapUser(QStringLiteral("del-alice"), QStringLiteral("Delete Alice"));
    const auto delBob = bootstrapUser(QStringLiteral("del-bob"), QStringLiteral("Delete Bob"));
    const auto delCarol = bootstrapUser(QStringLiteral("del-carol"), QStringLiteral("Delete Carol"));
    QVERIFY(delAlice.has_value());
    QVERIFY(delBob.has_value());
    QVERIFY(delCarol.has_value());
    QVERIFY(makeFriends(*delAlice, *delBob));
    QVERIFY(makeFriends(*delAlice, *delCarol));

    const HttpResponse bobToAlice = sendMedia(
        delBob->token,
        QByteArrayLiteral("b51c2d8a-4b3e-4f5a-9c7d-1e2f3a4b5c6d"),
        delAlice->id,
        QStringLiteral("From Bob"),
        true,
        jpeg,
        QByteArrayLiteral("image/jpeg"));
    QCOMPARE(bobToAlice.status, 201);
    const QString bobToAliceId = bobToAlice.json.value(QStringLiteral("id")).toString();
    const HttpResponse aliceToBob = sendMedia(
        delAlice->token,
        QByteArrayLiteral("c51c2d8a-4b3e-4f5a-9c7d-1e2f3a4b5c6d"),
        delBob->id,
        QStringLiteral("From Alice"),
        true,
        jpeg,
        QByteArrayLiteral("image/jpeg"));
    QCOMPARE(aliceToBob.status, 201);
    const QString aliceToBobId = aliceToBob.json.value(QStringLiteral("id")).toString();
    const HttpResponse aliceToCarol = sendNote(
        delAlice->token,
        QByteArrayLiteral("d51c2d8a-4b3e-4f5a-9c7d-1e2f3a4b5c6d"),
        delCarol->id,
        QStringLiteral("Note to Carol"));
    QCOMPARE(aliceToCarol.status, 201);
    const QString aliceToCarolId = aliceToCarol.json.value(QStringLiteral("id")).toString();
    QString activeInvitationId;
    QVERIFY(!createInvitationCode(delAlice->token, &activeInvitationId).isEmpty());

    PgResult delMediaKeys = connection.execParams(
        QByteArrayLiteral("SELECT m.storage_key, m.preview_storage_key FROM posts p JOIN media m ON m.id = p.media_id WHERE p.id IN ($1::uuid, $2::uuid)"),
        {bobToAliceId.toUtf8(), aliceToBobId.toUtf8()});
    QVERIFY(delMediaKeys.ok());
    QCOMPARE(delMediaKeys.rows(), 2);
    QStringList delFilePaths;
    for (int row = 0; row < delMediaKeys.rows(); ++row) {
        delFilePaths.append(mediaDir_.filePath(delMediaKeys.value(row, 0)));
        delFilePaths.append(mediaDir_.filePath(delMediaKeys.value(row, 1)));
        QVERIFY(QFile::exists(delFilePaths.last()));
    }
    for (const QString& path : delFilePaths) {
        QVERIFY(QFile::exists(path));
    }

    const HttpResponse deleted = request(
        QByteArrayLiteral("DELETE"), QStringLiteral("/v1/me"), delAlice->token);
    QCOMPARE(deleted.status, 204);
    QCOMPARE(request(QByteArrayLiteral("GET"), QStringLiteral("/v1/me"), delAlice->token).status, 401);
    QCOMPARE(request(QByteArrayLiteral("GET"), QStringLiteral("/v1/friends"), delAlice->token).status, 401);
    QCOMPARE(scalar(QByteArrayLiteral("SELECT (deleted_at IS NOT NULL)::text FROM accounts WHERE id = $1::uuid"), {delAlice->id.toUtf8()}), QStringLiteral("true"));
    QCOMPARE(scalar(QByteArrayLiteral("SELECT (canceled_at IS NOT NULL)::text FROM invitations WHERE id = $1::uuid"), {activeInvitationId.toUtf8()}), QStringLiteral("true"));
    QCOMPARE(scalar(QByteArrayLiteral("SELECT count(*)::text FROM friendships WHERE account_low = $1::uuid OR account_high = $1::uuid"), {delAlice->id.toUtf8()}), QStringLiteral("0"));
    QCOMPARE(request(QByteArrayLiteral("GET"), QStringLiteral("/v1/posts/%1").arg(bobToAliceId), delBob->token).status, 404);
    QCOMPARE(request(QByteArrayLiteral("GET"), QStringLiteral("/v1/posts/%1").arg(aliceToBobId), delBob->token).status, 404);
    QCOMPARE(request(QByteArrayLiteral("GET"), QStringLiteral("/v1/posts/%1").arg(aliceToCarolId), delCarol->token).status, 404);
    QCOMPARE(scalar(QByteArrayLiteral("SELECT count(*)::text FROM media_purge_jobs j JOIN media m ON m.id = j.media_id JOIN posts p ON p.media_id = m.id WHERE p.id IN ($1::uuid, $2::uuid) AND j.reason = 'account_deleted' AND j.completed_at IS NULL"), {bobToAliceId.toUtf8(), aliceToBobId.toUtf8()}), QStringLiteral("2"));

    CleanupSummary deletionCleanup;
    QVERIFY2(runCleanup(connection, storage, &deletionCleanup, &cleanupError), qPrintable(cleanupError));
    for (const QString& path : delFilePaths) {
        QVERIFY(!QFile::exists(path));
    }

    const auto blockAlice = bootstrapUser(QStringLiteral("block-read-alice"), QStringLiteral("Block Read Alice"));
    const auto blockBob = bootstrapUser(QStringLiteral("block-read-bob"), QStringLiteral("Block Read Bob"));
    QVERIFY(blockAlice.has_value());
    QVERIFY(blockBob.has_value());
    QVERIFY(makeFriends(*blockAlice, *blockBob));
    const HttpResponse blockTarget = sendMedia(
        blockAlice->token,
        QByteArrayLiteral("e51c2d8a-4b3e-4f5a-9c7d-1e2f3a4b5c6d"),
        blockBob->id,
        QStringLiteral("Blocked read"),
        true,
        jpeg,
        QByteArrayLiteral("image/jpeg"));
    QCOMPARE(blockTarget.status, 201);
    const QString blockPostId = blockTarget.json.value(QStringLiteral("id")).toString();
    QCOMPARE(request(QByteArrayLiteral("POST"), QStringLiteral("/v1/posts/%1/hide").arg(blockPostId), blockBob->token).status, 204);
    QCOMPARE(requestJson(QByteArrayLiteral("POST"), QStringLiteral("/v1/blocks"), blockAlice->token, QJsonObject{{QStringLiteral("accountId"), blockBob->id}}).status, 204);
    for (const TestUser& user : {*blockAlice, *blockBob}) {
        QCOMPARE(request(QByteArrayLiteral("GET"), QStringLiteral("/v1/posts/%1").arg(blockPostId), user.token).status, 404);
        QCOMPARE(request(QByteArrayLiteral("GET"), QStringLiteral("/v1/posts/%1/preview").arg(blockPostId), user.token).status, 404);
        QCOMPARE(request(QByteArrayLiteral("GET"), QStringLiteral("/v1/posts/%1/media").arg(blockPostId), user.token).status, 404);
    }
    QCOMPARE(request(QByteArrayLiteral("DELETE"), QStringLiteral("/v1/blocks/%1").arg(blockBob->id), blockAlice->token).status, 204);
    QCOMPARE(request(QByteArrayLiteral("GET"), QStringLiteral("/v1/posts/%1").arg(blockPostId), blockAlice->token).status, 200);
    QCOMPARE(request(QByteArrayLiteral("GET"), QStringLiteral("/v1/posts/%1/media").arg(blockPostId), blockAlice->token).status, 200);
    QCOMPARE(request(QByteArrayLiteral("GET"), QStringLiteral("/v1/posts/%1").arg(blockPostId), blockBob->token).status, 404);
    QCOMPARE(request(QByteArrayLiteral("GET"), QStringLiteral("/v1/posts/%1/media").arg(blockPostId), blockBob->token).status, 404);

    const auto raceAlice = bootstrapUser(QStringLiteral("race-delete-alice"), QStringLiteral("Race Delete Alice"));
    const auto raceBob = bootstrapUser(QStringLiteral("race-delete-bob"), QStringLiteral("Race Delete Bob"));
    QVERIFY(raceAlice.has_value());
    QVERIFY(raceBob.has_value());
    QVERIFY(makeFriends(*raceAlice, *raceBob));
    const QByteArray raceKey = QByteArrayLiteral("f51c2d8a-4b3e-4f5a-9c7d-1e2f3a4b5c6d");
    QNetworkReply* deleteReply = startRequestRaw(
        QByteArrayLiteral("DELETE"), QStringLiteral("/v1/me"), raceAlice->token, {}, {});
    QNetworkReply* raceSendReply = startSendMedia(
        raceAlice->token,
        raceKey,
        raceBob->id,
        QStringLiteral("Race delete"),
        true,
        jpeg,
        QByteArrayLiteral("image/jpeg"));
    const HttpResponse raceDelete = finishReply(deleteReply);
    const HttpResponse raceSend = finishReply(raceSendReply);
    QCOMPARE(raceDelete.status, 204);
    QCOMPARE(request("GET", "/v1/me", raceAlice->token).status, 401);
    const auto afterRace = request("GET", "/v1/posts/received", raceBob->token);
    QCOMPARE(afterRace.status, 200);
    QVERIFY(afterRace.json.value("items").isArray() && afterRace.json.value("items").toArray().isEmpty());
    QVERIFY(raceSend.status == 201 || raceSend.status == 401 || raceSend.status == 403);
    if (raceSend.status == 201) {
        const QString racePostId = raceSend.json.value(QStringLiteral("id")).toString();
        QVERIFY(!racePostId.isEmpty());
    }
    QCOMPARE(scalar(QByteArrayLiteral("SELECT (deleted_at IS NOT NULL)::text FROM accounts WHERE id = $1::uuid"), {raceAlice->id.toUtf8()}), QStringLiteral("true"));
    CleanupSummary raceCleanup;
    QVERIFY2(runCleanup(connection, storage, &raceCleanup, &cleanupError), qPrintable(cleanupError));
    PgResult raceMedia = connection.execParams(
        QByteArrayLiteral("SELECT m.storage_key, m.preview_storage_key FROM posts p JOIN media m ON m.id = p.media_id WHERE p.sender_id = $1::uuid OR p.recipient_id = $1::uuid"),
        {raceAlice->id.toUtf8()});
    QVERIFY(raceMedia.ok());
    for (int row = 0; row < raceMedia.rows(); ++row) {
        QVERIFY(!QFile::exists(mediaDir_.filePath(raceMedia.value(row, 0))));
        QVERIFY(!QFile::exists(mediaDir_.filePath(raceMedia.value(row, 1))));
    }

    const QString orphanOld = mediaDir_.filePath(QStringLiteral("orphan-old.media"));
    const QString orphanNew = mediaDir_.filePath(QStringLiteral("orphan-new.media"));
    QFile oldFile(orphanOld);
    QVERIFY(oldFile.open(QIODevice::WriteOnly));
    oldFile.write("old");
    oldFile.close();
    QVERIFY(oldFile.open(QIODevice::ReadWrite));
    QVERIFY(oldFile.setFileTime(QDateTime::currentDateTime().addDays(-2), QFileDevice::FileModificationTime));
    oldFile.close();
    QFile newFile(orphanNew);
    QVERIFY(newFile.open(QIODevice::WriteOnly));
    newFile.write("new");
    newFile.close();

    const QString stagedStorageKey = newStorageKey(QStringLiteral(".media"));
    const QString stagedPreviewKey = newStorageKey(QStringLiteral(".preview.jpg"));
    QVERIFY(storage.store(QByteArrayLiteral("staged"), QByteArrayLiteral("\xff\xd8staged"), stagedStorageKey, stagedPreviewKey));
    PgResult stagedInsert = connection.execParams(
        QByteArrayLiteral("INSERT INTO media (kind, content_type, size_bytes, width, height, frame_count, storage_key, preview_storage_key, uploaded_at) VALUES ('jpeg', 'image/jpeg', 6, 1, 1, 1, $1, $2, now() - interval '25 hours') RETURNING id::text"),
        {stagedStorageKey.toUtf8(), stagedPreviewKey.toUtf8()});
    QVERIFY(stagedInsert.ok());
    const QString stagedMediaId = stagedInsert.value(0, 0);
    QVERIFY(QFile::exists(mediaDir_.filePath(stagedStorageKey)));
    QVERIFY(QFile::exists(mediaDir_.filePath(stagedPreviewKey)));

    // Force a failure between original and preview removal, then retry the pending job.
    const QString preview = mediaDir_.filePath(stagedPreviewKey);
    QVERIFY(QFile::rename(preview, preview + ".saved"));
    QVERIFY(QDir().mkdir(preview));
    CleanupSummary interruptedCleanup;
    QVERIFY(!runCleanup(connection, storage, &interruptedCleanup, &cleanupError));
    QCOMPARE(cleanupError, QStringLiteral("Unable to remove media objects."));
    QVERIFY(!QFile::exists(mediaDir_.filePath(stagedStorageKey)));
    QCOMPARE(scalar("SELECT count(*) FROM media_purge_jobs WHERE media_id = $1 AND completed_at IS NULL", {stagedMediaId.toUtf8()}), QStringLiteral("1"));
    QVERIFY(QDir().rmdir(preview));
    QVERIFY(QFile::rename(preview + ".saved", preview));
    QVERIFY2(runCleanup(connection, storage, &interruptedCleanup, &cleanupError), qPrintable(cleanupError));
    QVERIFY(QFile::exists(orphanOld));
    QVERIFY2(removeOrphanFiles(connection, storage, &interruptedCleanup, &cleanupError), qPrintable(cleanupError));
    QVERIFY(!QFile::exists(orphanOld));
    QVERIFY(QFile::exists(orphanNew));
    QVERIFY(!QFile::exists(mediaDir_.filePath(stagedStorageKey)));
    QVERIFY(!QFile::exists(mediaDir_.filePath(stagedPreviewKey)));
    QCOMPARE(scalar(QByteArrayLiteral("SELECT (purged_at IS NOT NULL)::text FROM media WHERE id = $1::uuid"), {stagedMediaId.toUtf8()}), QStringLiteral("true"));
    QCOMPARE(scalar(QByteArrayLiteral("SELECT count(*)::text FROM media_purge_jobs WHERE media_id = $1::uuid AND reason = 'abandoned_upload' AND completed_at IS NOT NULL"), {stagedMediaId.toUtf8()}), QStringLiteral("1"));
    QFile::remove(orphanNew);
}

void IdentityRelationshipTests::postsAreDeletedAfterOneDay() {
    QString error;
    PgConnection connection = PgConnection::open(databaseUrl_, &error);
    QVERIFY2(connection.isOpen(), qPrintable(error));
    const auto count = [&](const QByteArray& sql, const QString& parameter) {
        PgResult result = connection.execParams(sql, {parameter.toUtf8()});
        return result.ok() && result.rows() == 1 ? result.value(0, 0).toInt() : -1;
    };
    const auto age = [&](const QString& id, const QByteArray& interval) {
        return connection.execParams("UPDATE posts SET created_at = now() - $2::interval WHERE id = $1::uuid", {id.toUtf8(), interval}).ok();
    };
    const auto alice = bootstrapUser(QStringLiteral("expiry-alice"), QStringLiteral("Alice"));
    const auto bob = bootstrapUser(QStringLiteral("expiry-bob"), QStringLiteral("Bob"));
    QVERIFY(alice && bob && makeFriends(*alice, *bob));

    const QByteArray png = makeImageBytes("png", 8, 6, Qt::blue);
    const auto expired = sendMedia(alice->token, uuidForIndex(9001).toLatin1(), bob->id, QStringLiteral("Gone"), true, png, "image/png");
    const auto retracted = sendMedia(alice->token, uuidForIndex(9002).toLatin1(), bob->id, QStringLiteral("Retracted"), true, png, "image/png");
    const auto fresh = sendMedia(alice->token, uuidForIndex(9003).toLatin1(), bob->id, QStringLiteral("Still here"), true, png, "image/png");
    QCOMPARE(expired.status, 201);
    QCOMPARE(retracted.status, 201);
    QCOMPARE(fresh.status, 201);
    const auto idOf = [](const HttpResponse& response) { return response.json.value(QStringLiteral("id")).toString(); };
    const auto time = [](const HttpResponse& response, const char* name) {
        return QDateTime::fromString(response.json.value(QLatin1String(name)).toString(), Qt::ISODate);
    };
    QCOMPARE(time(fresh, "createdAt").secsTo(time(fresh, "expiresAt")), 24 * 60 * 60);
    QCOMPARE(request("POST", QStringLiteral("/v1/posts/%1/retract").arg(idOf(retracted)), alice->token).status, 204);

    PgResult keys = connection.execParams(
        "SELECT m.id::text, m.storage_key, m.preview_storage_key FROM posts p JOIN media m ON m.id = p.media_id WHERE p.id = $1::uuid",
        {idOf(expired).toUtf8()});
    QVERIFY(keys.ok() && keys.rows() == 1);
    const QString mediaId = keys.value(0, 0);
    const QStringList files{mediaDir_.filePath(keys.value(0, 1)), mediaDir_.filePath(keys.value(0, 2))};

    // Just inside the limit the post is still there; just past it nobody can reach it,
    // even though cleanup has not run yet.
    QVERIFY(age(idOf(expired), "23 hours 59 minutes"));
    QCOMPARE(request("GET", QStringLiteral("/v1/posts/%1").arg(idOf(expired)), bob->token).status, 200);
    QVERIFY(age(idOf(expired), "24 hours"));
    QVERIFY(age(idOf(retracted), "24 hours"));
    for (const TestUser* user : {&*alice, &*bob}) {
        for (const char* suffix : {"", "/preview", "/media"}) {
            QCOMPARE(request("GET", QStringLiteral("/v1/posts/%1%2").arg(idOf(expired), QLatin1String(suffix)), user->token).status, 404);
        }
    }
    QCOMPARE(request("POST", QStringLiteral("/v1/posts/%1/hide").arg(idOf(expired)), bob->token).status, 404);
    QCOMPARE(request("POST", QStringLiteral("/v1/posts/%1/retract").arg(idOf(expired)), alice->token).status, 404);
    for (const auto& page : {request("GET", "/v1/posts/received", bob->token), request("GET", "/v1/posts/sent", alice->token)}) {
        const QJsonArray items = page.json.value(QStringLiteral("items")).toArray();
        QCOMPARE(items.size(), 1);
        QCOMPARE(items.first().toObject().value(QStringLiteral("id")).toString(), idOf(fresh));
        QVERIFY(items.first().toObject().contains(QStringLiteral("expiresAt")));
    }

    // Cleanup leaves no trace of the note, its picture or its metadata. A file that cannot be
    // removed is retried, and does not keep the note text alive.
    MediaStorage storage(mediaDir_.path());
    QVERIFY(QFile::rename(files.at(1), files.at(1) + ".saved") && QDir().mkdir(files.at(1)));
    CleanupSummary summary;
    QVERIFY(!runCleanup(connection, storage, &summary, &error));
    QCOMPARE(count("SELECT count(*) FROM posts WHERE id = $1::uuid", idOf(expired)), 0);
    QVERIFY(QDir().rmdir(files.at(1)) && QFile::rename(files.at(1) + ".saved", files.at(1)));
    QVERIFY2(runCleanup(connection, storage, &summary, &error), qPrintable(error));
    QCOMPARE(count("SELECT count(*) FROM posts WHERE id = $1::uuid", idOf(retracted)), 0);
    QCOMPARE(count("SELECT count(*) FROM media WHERE id = $1::uuid", mediaId), 0);
    QVERIFY(!QFile::exists(files.at(0)) && !QFile::exists(files.at(1)));
    QCOMPARE(count("SELECT count(*) FROM media m WHERE attached_at IS NOT NULL AND NOT EXISTS (SELECT 1 FROM posts p WHERE p.media_id = m.id) AND $1 <> ''", mediaId), 0);

    QCOMPARE(request("GET", QStringLiteral("/v1/posts/%1/media").arg(idOf(fresh)), bob->token).status, 200);
    QCOMPARE(request("GET", "/v1/friends", alice->token).json.value(QStringLiteral("items")).toArray().size(), 1);
}

void IdentityRelationshipTests::cleanupContinuesPastStuckFiles() {
    QString error;
    PgConnection connection = PgConnection::open(databaseUrl_, &error);
    QVERIFY2(connection.isOpen(), qPrintable(error));
    const auto alice = bootstrapUser(QStringLiteral("stuck-alice"), QStringLiteral("Alice"));
    const auto bob = bootstrapUser(QStringLiteral("stuck-bob"), QStringLiteral("Bob"));
    QVERIFY(alice && bob && makeFriends(*alice, *bob));
    const QByteArray png = makeImageBytes("png", 8, 6, Qt::blue);
    for (int index = 0; index < 3; ++index) {
        QCOMPARE(sendMedia(alice->token, uuidForIndex(index).toLatin1(), bob->id, {}, false, png, "image/png").status, 201);
    }
    const auto keys = connection.execParams(
        "SELECT m.storage_key FROM posts p JOIN media m ON m.id = p.media_id WHERE p.sender_id = $1::uuid", {alice->id.toUtf8()});
    QVERIFY(keys.ok() && keys.rows() == 3);
    const QString stuck = mediaDir_.filePath(keys.value(0, 0));
    QVERIFY(QFile::remove(stuck) && QDir().mkpath(stuck + "/inside"));
    QVERIFY(connection.execParams("UPDATE posts SET created_at = now() - interval '2 days' WHERE sender_id = $1::uuid", {alice->id.toUtf8()}).ok());

    MediaStorage storage(mediaDir_.path());
    CleanupSummary summary;
    QVERIFY(!runCleanup(connection, storage, &summary, &error));
    QCOMPARE(summary.postsExpired, 3);
    QCOMPARE(summary.jobsCompleted, 2);
    QVERIFY(!QFile::exists(mediaDir_.filePath(keys.value(1, 0))) && !QFile::exists(mediaDir_.filePath(keys.value(2, 0))));

    QVERIFY(QDir(stuck).removeRecursively());
    CleanupSummary retry;
    QVERIFY2(runCleanup(connection, storage, &retry, &error), qPrintable(error));
    QCOMPARE(retry.jobsCompleted, 1);
}

void IdentityRelationshipTests::picturesAreStoredSmaller() {
    const auto alice = bootstrapUser(QStringLiteral("shrink-alice"), QStringLiteral("Alice"));
    const auto bob = bootstrapUser(QStringLiteral("shrink-bob"), QStringLiteral("Bob"));
    QVERIFY(alice && bob && makeFriends(*alice, *bob));
    const auto bytesOf = [](const QImage& image, const char* format) {
        QBuffer buffer;
        return buffer.open(QIODevice::WriteOnly) && image.save(&buffer, format) ? buffer.data() : QByteArray();
    };
    int key = 0;
    // Sends a picture and returns what comes back: its metadata, the picture and the preview.
    struct Stored { QJsonObject media; QImage full; QImage preview; };
    const auto store = [&](const QByteArray& bytes, const QByteArray& type) {
        const auto post = sendMedia(alice->token, uuidForIndex(++key).toLatin1(), bob->id, {}, false, bytes, type);
        const QString path = QStringLiteral("/v1/posts/") + post.json.value("id").toString();
        const auto full = request("GET", path + "/media", bob->token);
        Stored stored{post.json.value("media").toObject(), QImage::fromData(full.raw), QImage::fromData(request("GET", path + "/preview", bob->token).raw)};
        if (post.status != 201 || full.raw.size() != stored.media.value("sizeBytes").toInt()
            || stored.full.size() != QSize(stored.media.value("width").toInt(), stored.media.value("height").toInt())) {
            return Stored{};
        }
        return stored;
    };

    const Stored wide = store(makeImageBytes("jpeg", 4000, 3000, Qt::red), "image/jpeg");
    QCOMPARE(wide.full.size(), QSize(2048, 1536));
    QCOMPARE(wide.preview.size(), QSize(480, 360));
    const Stored tall = store(makeImageBytes("jpeg", 1000, 4000, Qt::red), "image/jpeg");
    QCOMPARE(tall.full.size(), QSize(512, 2048));
    QCOMPARE(tall.preview.size(), QSize(120, 480));
    const Stored thin = store(makeImageBytes("png", 8000, 1, Qt::red), "image/png");
    QCOMPARE(thin.full.size(), QSize(2048, 1));
    QCOMPARE(thin.preview.size(), QSize(480, 1));
    const Stored small = store(makeImageBytes("jpeg", 300, 200, Qt::red), "image/jpeg");
    QCOMPARE(small.full.size(), QSize(300, 200));
    QCOMPARE(small.preview.size(), QSize(300, 200));

    // Photos rotated by their metadata keep their orientation after shrinking.
    QBuffer rotated;
    QVERIFY(rotated.open(QIODevice::WriteOnly));
    QImageWriter writer(&rotated, "jpeg");
    writer.setTransformation(QImageIOHandler::TransformationRotate90);
    QImage landscape(3000, 1500, QImage::Format_RGB32);
    landscape.fill(Qt::red);
    QVERIFY(writer.write(landscape));
    QCOMPARE(store(rotated.data(), "image/jpeg").full.size(), QSize(1024, 2048));

    // A screenshot stays PNG. A photo saved as PNG becomes JPEG, unless it has transparency.
    const Stored screenshot = store(makeImageBytes("png", 1080, 2400, Qt::blue), "image/png");
    QCOMPARE(screenshot.media.value("contentType").toString(), QStringLiteral("image/png"));
    QCOMPARE(screenshot.full.size(), QSize(921, 2048));
    QImage noise(900, 900, QImage::Format_ARGB32);
    quint32 state = 1;
    for (int y = 0; y < noise.height(); ++y) {
        for (int x = 0; x < noise.width(); ++x) {
            state = state * 1664525u + 1013904223u;
            noise.setPixel(x, y, (state >> 8) | 0xff000000u);
        }
    }
    const Stored photo = store(bytesOf(noise, "png"), "image/png");
    QCOMPARE(photo.media.value("kind").toString(), QStringLiteral("jpeg"));
    QCOMPARE(photo.media.value("contentType").toString(), QStringLiteral("image/jpeg"));
    noise.setPixel(5, 5, qRgba(0, 0, 0, 0));
    const Stored sticker = store(bytesOf(noise, "png"), "image/png");
    QCOMPARE(sticker.media.value("kind").toString(), QStringLiteral("png"));
    QCOMPARE(qAlpha(sticker.full.pixel(5, 5)), 0);
}

void IdentityRelationshipTests::sendingLimits() {
    const QByteArray png = makeImageBytes("png", 8, 6, Qt::blue);
    const auto alice = bootstrapUser(QStringLiteral("limit-alice"), QStringLiteral("Alice"));
    const auto bob = bootstrapUser(QStringLiteral("limit-bob"), QStringLiteral("Bob"));
    QVERIFY(alice && bob && makeFriends(*alice, *bob));
    const auto sample = sendMedia(bob->token, uuidForIndex(1).toLatin1(), alice->id, {}, false, png, "image/png");
    QCOMPARE(sample.status, 201);
    const int pictureBytes = sample.json.value("media").toObject().value("sizeBytes").toInt();

    const quint16 mainPort = port_;
    const auto restorePort = qScopeGuard([&]() { port_ = mainPort; });
    // Three posts, and room for two pictures.
    Api api(databaseUrl_, QString::fromLatin1(kServerUrl), QByteArrayLiteral("server-test-cursor-secret-0123456789"), mediaDir_.path(), {3, 2 * pictureBytes});
    QHttpServer server;
    QVERIFY(api.registerRoutes(server));
    auto* tcpServer = new QTcpServer();
    QVERIFY(tcpServer->listen(QHostAddress::LocalHost, 0) && server.bind(tcpServer));
    port_ = tcpServer->serverPort();

    QCOMPARE(sendMedia(alice->token, uuidForIndex(1).toLatin1(), bob->id, {}, false, png, "image/png").status, 201);
    const auto second = sendMedia(alice->token, uuidForIndex(2).toLatin1(), bob->id, {}, false, png, "image/png");
    QCOMPARE(second.status, 201);
    const int files = QDir(mediaDir_.path()).entryList(QDir::Files).size();
    const auto tooLarge = sendMedia(alice->token, uuidForIndex(3).toLatin1(), bob->id, {}, false, png, "image/png");
    QCOMPARE(tooLarge.status, 429);
    QCOMPARE(tooLarge.json.value("code").toString(), QStringLiteral("rate_limited"));
    QCOMPARE(QDir(mediaDir_.path()).entryList(QDir::Files).size(), files);
    QCOMPARE(sendNote(alice->token, uuidForIndex(4).toLatin1(), bob->id, "Notes still fit").status, 201);
    QCOMPARE(sendNote(alice->token, uuidForIndex(5).toLatin1(), bob->id, "Fourth").status, 429);

    // Retrying a delivered post still works, retracting frees nothing, and others are unaffected.
    QCOMPARE(sendNote(alice->token, uuidForIndex(4).toLatin1(), bob->id, "Notes still fit").status, 200);
    QCOMPARE(request("POST", QStringLiteral("/v1/posts/%1/retract").arg(second.json.value("id").toString()), alice->token).status, 204);
    QCOMPARE(sendNote(alice->token, uuidForIndex(5).toLatin1(), bob->id, "Fourth").status, 429);
    QCOMPARE(sendNote(bob->token, uuidForIndex(2).toLatin1(), alice->id, "Hello").status, 201);

    // Room returns as posts pass 24 hours, and parallel sends cannot overrun it.
    QString error;
    PgConnection connection = PgConnection::open(databaseUrl_, &error);
    QVERIFY2(connection.isOpen(), qPrintable(error));
    QVERIFY(connection.execParams("UPDATE posts SET created_at = now() - interval '24 hours' WHERE id = $1::uuid", {second.json.value("id").toString().toUtf8()}).ok());
    QList<QNetworkReply*> replies;
    for (int index = 10; index < 14; ++index) {
        replies.append(startSendMedia(alice->token, uuidForIndex(index).toLatin1(), bob->id, {}, false, png, "image/png"));
    }
    int delivered = 0;
    for (QNetworkReply* reply : replies) {
        const int status = finishReply(reply).status;
        QVERIFY(status == 201 || status == 429);
        delivered += status == 201;
    }
    QCOMPARE(delivered, 1);
}

void IdentityRelationshipTests::privacyMatrix_data() {
    QTest::addColumn<QString>("transition");
    QTest::addColumn<bool>("reverse");
    for (const auto* name : {"delivered", "hide", "unfriend", "block", "retract", "delete-sender", "delete-recipient"}) {
        for (bool reverse : {false, true}) {
            const auto tag = QByteArray(name) + (reverse ? "-ba" : "-ab");
            QTest::newRow(tag.constData()) << QString::fromLatin1(name) << reverse;
        }
    }
}

void IdentityRelationshipTests::privacyMatrix() {
    QFETCH(QString, transition);
    QFETCH(bool, reverse);
    const auto user = [&](const QString& name) {
        return bootstrapUser(QStringLiteral("matrix-%1-%2-%3").arg(transition).arg(int(reverse)).arg(name), name);
    };
    const auto alice = user("Alice"), bob = user("Bob"), carol = user("Carol"), dana = user("Dana");
    QVERIFY(alice && bob && carol && dana);
    QVERIFY(makeFriends(*alice, *bob));
    QVERIFY(makeFriends(*alice, *carol));
    QVERIFY(makeFriends(*bob, *carol));
    const auto& sender = reverse ? *bob : *alice;
    const auto& recipient = reverse ? *alice : *bob;
    int key = 0;
    const auto nextKey = [&]() { return uuidForIndex(++key).toLatin1(); };
    const QString caption = QStringLiteral("Synthetic caption");
    const QList<HttpResponse> posts{
        sendNote(sender.token, nextKey(), recipient.id, caption),
        sendMedia(sender.token, nextKey(), recipient.id, caption, true, makeImageBytes("png", 8, 6, Qt::blue), "image/png"),
        sendMedia(sender.token, nextKey(), recipient.id, caption, true, makeGifBytes(true, false), "image/gif")};
    QStringList ids;
    for (const auto& post : posts) {
        QCOMPARE(post.status, 201);
        const auto id = post.json.value("id").toString();
        QVERIFY(!id.isEmpty() && !ids.contains(id));
        ids.append(id);
    }
    const auto verify = [&](bool sent, bool received, const TestUser* deleted = nullptr) {
        for (const auto* viewer : {&sender, &recipient, &*carol, &*dana}) {
            if (viewer == deleted) {
                QCOMPARE(request("GET", "/v1/me", viewer->token).status, 401);
                continue;
            }
            const bool visible = (viewer == &sender && sent) || (viewer == &recipient && received);
            for (bool outgoing : {false, true}) {
                const auto page = request("GET", outgoing ? "/v1/posts/sent" : "/v1/posts/received", viewer->token);
                QCOMPARE(page.status, 200);
                QVERIFY(page.json.value("items").isArray());
                QStringList found;
                for (const auto& item : page.json.value("items").toArray())
                    found.append(item.toObject().value("id").toString());
                for (const auto& id : ids)
                    QCOMPARE(found.count(id), visible && outgoing == (viewer == &sender) ? 1 : 0);
            }
            for (int i = 0; i < ids.size(); ++i) {
                for (const auto* suffix : {"", "/preview", "/media"}) {
                    const auto response = request("GET", "/v1/posts/" + ids[i] + suffix, viewer->token);
                    if (!visible || (i == 0 && *suffix)) {
                        QCOMPARE(response.status, 404);
                        QCOMPARE(response.json.value("code").toString(), QStringLiteral("post_not_found"));
                    } else if (!*suffix) {
                        QCOMPARE(response.status, 200);
                        QCOMPARE(response.json, posts[i].json);
                    } else {
                        QCOMPARE(response.status, 200);
                        QVERIFY(!response.raw.isEmpty());
                        const auto type = QByteArray(suffix) == "/preview" ? "image/jpeg" : (i == 1 ? "image/png" : "image/gif");
                        QVERIFY(response.contentType.startsWith(type));
                    }
                }
            }
        }
    };
    const auto sends = [&](int forward, int backward) {
        QCOMPARE(sendNote(sender.token, nextKey(), recipient.id, caption).status, forward);
        QCOMPARE(sendNote(recipient.token, nextKey(), sender.id, caption).status, backward);
    };
    if (transition.startsWith("delete-")) {
        const bool from = transition == "delete-sender";
        const auto& deleted = from ? sender : recipient;
        QCOMPARE(request("DELETE", "/v1/me", deleted.token).status, 204);
        verify(false, false, &deleted);
        sends(from ? 401 : 403, from ? 403 : 401);
        return;
    }
    const bool hidden = transition == "hide";
    const bool retracted = transition == "retract";
    if (hidden || retracted) {
        for (const auto& id : ids) {
            const auto path = "/v1/posts/" + id + "/" + transition;
            QCOMPARE(request("POST", path, hidden ? sender.token : recipient.token).status, 404);
            for (int repeat = 0; repeat < 2; ++repeat)
                QCOMPARE(request("POST", path, hidden ? recipient.token : sender.token).status, 204);
        }
    }
    if (transition == "unfriend") {
        QCOMPARE(request("DELETE", "/v1/friendships/" + recipient.id, sender.token).status, 204);
        verify(true, true);
        sends(403, 403);
        return;
    }
    if (transition != "block") {
        verify(!retracted, !hidden && !retracted);
        sends(201, 201);
        if (transition == "delivered") return;
    }
    QCOMPARE(requestJson("POST", "/v1/blocks", alice->token, {{"accountId", bob->id}}).status, 204);
    verify(false, false);
    sends(403, 403);
    QCOMPARE(requestJson("POST", "/v1/blocks", bob->token, {{"accountId", alice->id}}).status, 204);
    verify(false, false);
    sends(403, 403);
    QCOMPARE(request("DELETE", "/v1/blocks/" + bob->id, alice->token).status, 204);
    verify(false, false);
    sends(403, 403);
    QCOMPARE(request("DELETE", "/v1/blocks/" + alice->id, bob->token).status, 204);
    verify(!retracted, !hidden && !retracted);
    sends(403, 403);
    QVERIFY(makeFriends(sender, recipient));
    sends(201, 201);
}

QTEST_GUILESS_MAIN(IdentityRelationshipTests)
#include "identity_relationship_tests.moc"
