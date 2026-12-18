#include "ApiClient.h"
#include "BoardModel.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QHash>
#include <QHostAddress>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLinearGradient>
#include <QMap>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSet>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTest>
#include <QThread>
#include <QUrl>
#include <QVariant>

#include <functional>

namespace {

const QString kAliceId = QStringLiteral("aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaaa");
const QString kBobId = QStringLiteral("bbbbbbbb-bbbb-4bbb-8bbb-bbbbbbbbbbbb");
const QString kCarolId = QStringLiteral("cccccccc-cccc-4ccc-8ccc-cccccccccccc");
const QString kLeoId = QStringLiteral("dddddddd-dddd-4ddd-8ddd-dddddddddddd");

struct DemoPost {
    QString id;
    QString senderId;
    QString senderName;
    QString createdAt;
    QString previewText;
    QString fullNote;
    int media = 0;
    int art = 0;
};

// The fixtures have fixed dates, so once those are a day old they get a later expiry.
QString expiresAt(const DemoPost& post)
{
    const QDateTime real = QDateTime::fromString(post.createdAt, Qt::ISODate).addDays(1);
    return std::max(real, QDateTime::currentDateTimeUtc().addSecs(3600)).toUTC().toString(Qt::ISODate);
}

QByteArray sampleGifBytes()
{
    return QByteArray::fromHex(
        "47494638396103000100800000233c37ff805e21ff0b4e45545343415045322e300301000000"
        "21f90400190000002c00000000030001000002030c411400"
        "21f90400190000002c000000000300010000020304431400"
        "21f90400190000002c000000000300010000020304c114003b");
}

QImage drawArt(int variant, const QSize& size)
{
    QImage image(size, QImage::Format_RGB32);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing, true);
    const qreal w = size.width();
    const qreal h = size.height();

    if (variant == 2) {
        image.fill(QColor(QStringLiteral("#233c37")));
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(QStringLiteral("#ff805e")));
        painter.drawRoundedRect(QRectF(w * 0.28, h * 0.22, w * 0.44, h * 0.56), w * 0.06, w * 0.06);
        painter.setBrush(QColor(QStringLiteral("#f8f5ec")));
        painter.drawEllipse(QRectF(w * 0.43, h * 0.38, w * 0.14, w * 0.14));
        painter.setBrush(QColor(QStringLiteral("#ffdbb6")));
        painter.drawEllipse(QRectF(w * 0.52, h * 0.56, w * 0.07, w * 0.07));
        return image;
    }

    QLinearGradient sky(0, 0, 0, h);
    if (variant == 0) {
        sky.setColorAt(0.0, QColor(QStringLiteral("#bfdcee")));
        sky.setColorAt(0.6, QColor(QStringLiteral("#eaf0dc")));
        sky.setColorAt(1.0, QColor(QStringLiteral("#9cc4c0")));
    } else {
        sky.setColorAt(0.0, QColor(QStringLiteral("#f7e3c4")));
        sky.setColorAt(0.6, QColor(QStringLiteral("#f1d3a9")));
        sky.setColorAt(1.0, QColor(QStringLiteral("#c9a77c")));
    }
    painter.fillRect(image.rect(), sky);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(variant == 0 ? QStringLiteral("#ffc56e") : QStringLiteral("#fbf4e2")));
    painter.drawEllipse(QRectF(w * 0.68, h * 0.14, w * 0.16, w * 0.16));

    if (variant == 0) {
        QPainterPath hill;
        hill.moveTo(0, h * 0.62);
        hill.cubicTo(w * 0.25, h * 0.46, w * 0.45, h * 0.70, w * 0.68, h * 0.58);
        hill.cubicTo(w * 0.82, h * 0.52, w * 0.92, h * 0.58, w, h * 0.54);
        hill.lineTo(w, h);
        hill.lineTo(0, h);
        hill.closeSubpath();
        painter.setBrush(QColor(QStringLiteral("#6f9c74")));
        painter.drawPath(hill);

        QPainterPath river;
        river.moveTo(w * 0.20, h);
        river.cubicTo(w * 0.34, h * 0.78, w * 0.52, h * 0.84, w * 0.66, h * 0.68);
        river.lineTo(w * 0.80, h * 0.68);
        river.cubicTo(w * 0.62, h * 0.88, w * 0.52, h * 0.92, w * 0.44, h);
        river.closeSubpath();
        painter.setBrush(QColor(QStringLiteral("#7fb6c9")));
        painter.drawPath(river);

        painter.setBrush(QColor(QStringLiteral("#233c37")));
        painter.drawEllipse(QRectF(w * 0.16, h * 0.26, w * 0.045, w * 0.045));
        painter.drawEllipse(QRectF(w * 0.23, h * 0.30, w * 0.035, w * 0.035));
    } else {
        painter.fillRect(QRectF(0, h * 0.66, w, h * 0.34), QColor(QStringLiteral("#8fb0a6")));
        QPainterPath arch;
        arch.moveTo(w * 0.08, h * 0.68);
        arch.cubicTo(w * 0.30, h * 0.32, w * 0.70, h * 0.32, w * 0.92, h * 0.68);
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(QColor(QStringLiteral("#233c37")), w * 0.035, Qt::SolidLine, Qt::RoundCap));
        painter.drawPath(arch);
        painter.drawLine(QPointF(w * 0.06, h * 0.68), QPointF(w * 0.94, h * 0.68));
        painter.setPen(QPen(QColor(QStringLiteral("#f8f5ec")), w * 0.012, Qt::SolidLine, Qt::RoundCap));
        painter.drawLine(QPointF(w * 0.16, h * 0.80), QPointF(w * 0.38, h * 0.80));
        painter.drawLine(QPointF(w * 0.50, h * 0.86), QPointF(w * 0.78, h * 0.86));
    }
    return image;
}

QByteArray encodePng(const QImage& image)
{
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG");
    return bytes;
}

QJsonObject accountSummary(const QString& id, const QString& displayName)
{
    QJsonObject object;
    object.insert(QStringLiteral("id"), id);
    object.insert(QStringLiteral("displayName"), displayName);
    return object;
}

}

class DemoApiServer : public QObject {
public:
    explicit DemoApiServer(QObject* parent = nullptr)
        : QObject(parent)
    {
        posts_ = {
            {QStringLiteral("post-1"), kBobId, QStringLiteral("Bob"),
             QStringLiteral("2026-12-17T09:42:00Z"),
             QStringLiteral("Look at this animated find from the weekend."),
             QStringLiteral("Look at this animated find from the weekend. Took three tries to get the loop right."),
             2, 2},
            {QStringLiteral("post-2"), kCarolId, QStringLiteral("Carol"),
             QStringLiteral("2026-12-17T09:18:00Z"),
             QStringLiteral("Found the perfect corner table for our notebooks."),
             QStringLiteral("Found the perfect corner table for our notebooks. It looks out over the river."),
             1, 0},
            {QStringLiteral("post-3"), kLeoId, QStringLiteral("Leo"),
             QStringLiteral("2026-12-17T08:54:00Z"),
             QStringLiteral("Meet me for coffee at eleven by the river? I will bring the blue notebook."),
             QStringLiteral("Meet me for coffee at eleven by the river? I will bring the blue notebook."),
             0, 0},
            {QStringLiteral("post-4"), kBobId, QStringLiteral("Bob"),
             QStringLiteral("2026-12-17T08:26:00Z"),
             QStringLiteral("Sketch of the old bridge from the upper path."),
             QStringLiteral("Sketch of the old bridge from the upper path. The light was perfect this morning."),
             1, 1},
            {QStringLiteral("post-5"), kCarolId, QStringLiteral("Carol"),
             QStringLiteral("2026-12-17T07:48:00Z"),
             QStringLiteral("A little animated hello from the studio."),
             QStringLiteral("A little animated hello from the studio. Press pause if it moves too fast."),
             2, 2},
            {QStringLiteral("post-6"), kLeoId, QStringLiteral("Leo"),
             QStringLiteral("2026-12-17T07:12:00Z"),
             QStringLiteral("Walking home under the first snow."),
             QStringLiteral("Walking home under the first snow. Save me a seat by the window at lunch."),
             0, 0}
        };

        // For sent posts the person fields hold the recipient.
        sentPosts_ = {
            {QStringLiteral("sent-1"), kCarolId, QStringLiteral("Carol"),
             QStringLiteral("2026-12-17T09:30:00Z"),
             QStringLiteral("This is the bridge I told you about."), QString(), 1, 1},
            {QStringLiteral("sent-2"), kBobId, QStringLiteral("Bob"),
             QStringLiteral("2026-12-16T18:05:00Z"),
             QStringLiteral("Thanks for dinner! The soup recipe, please?"), QString(), 0, 0}
        };

        const QByteArray gif = sampleGifBytes();
        for (const DemoPost& post : posts_ + sentPosts_) {
            if (post.media == 0) {
                continue;
            }
            previewBytes_.insert(post.id, encodePng(drawArt(post.art, QSize(240, 180))));
            if (post.media == 2) {
                mediaBytes_.insert(post.id, gif);
                mediaTypes_.insert(post.id, QByteArrayLiteral("image/gif"));
            } else {
                mediaBytes_.insert(post.id, encodePng(drawArt(post.art, QSize(480, 360))));
                mediaTypes_.insert(post.id, QByteArrayLiteral("image/png"));
            }
        }

        connect(&server_, &QTcpServer::newConnection, this, [this]() {
            while (QTcpSocket* socket = server_.nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, this, [this, socket]() { handle(socket); });
                connect(socket, &QTcpSocket::disconnected, this, [this, socket]() {
                    buffers_.remove(socket);
                    socket->deleteLater();
                });
            }
        });
    }

    ~DemoApiServer() override
    {
        server_.close();
    }

    bool listen()
    {
        return server_.listen(QHostAddress::LocalHost, 0);
    }

    QString url() const
    {
        return QStringLiteral("http://127.0.0.1:%1").arg(server_.serverPort());
    }

private:
    const DemoPost* postById(const QString& id) const
    {
        for (const QList<DemoPost>* list : {&posts_, &sentPosts_}) {
            for (const DemoPost& post : *list) {
                if (post.id == id) {
                    return &post;
                }
            }
        }
        return nullptr;
    }

    QJsonValue mediaValue(const DemoPost& post) const
    {
        if (post.media == 0) {
            return QJsonValue(QJsonValue::Null);
        }
        QJsonObject media;
        media.insert(QStringLiteral("kind"), post.media == 2 ? QStringLiteral("gif") : QStringLiteral("png"));
        media.insert(QStringLiteral("contentType"), QString::fromLatin1(mediaTypes_.value(post.id)));
        media.insert(QStringLiteral("sizeBytes"), mediaBytes_.value(post.id).size());
        media.insert(QStringLiteral("width"), post.media == 2 ? 3 : 480);
        media.insert(QStringLiteral("height"), post.media == 2 ? 1 : 360);
        media.insert(QStringLiteral("frameCount"), post.media == 2 ? 3 : 1);
        media.insert(QStringLiteral("previewPath"), QStringLiteral("/v1/posts/%1/preview").arg(post.id));
        media.insert(QStringLiteral("mediaPath"), QStringLiteral("/v1/posts/%1/media").arg(post.id));
        return media;
    }

    void send(QTcpSocket* socket, int status, const QByteArray& body, const QByteArray& contentType = QByteArrayLiteral("application/json"))
    {
        QByteArray reason;
        if (status == 200) {
            reason = QByteArrayLiteral("OK");
        } else if (status == 201) {
            reason = QByteArrayLiteral("Created");
        } else if (status == 204) {
            reason = QByteArrayLiteral("No Content");
        } else {
            reason = QByteArrayLiteral("Not Found");
        }
        QByteArray response = QByteArrayLiteral("HTTP/1.1 ") + QByteArray::number(status) + ' ' + reason + QByteArrayLiteral("\r\n");
        if (status != 204) {
            response += QByteArrayLiteral("Content-Type: ") + contentType + QByteArrayLiteral("\r\n");
            response += QByteArrayLiteral("Content-Length: ") + QByteArray::number(body.size()) + QByteArrayLiteral("\r\n");
        }
        response += QByteArrayLiteral("Cache-Control: no-store\r\nConnection: close\r\n\r\n");
        if (status != 204) {
            response += body;
        }
        socket->write(response);
        socket->disconnectFromHost();
    }

    void handle(QTcpSocket* socket)
    {
        QByteArray& buffer = buffers_[socket];
        buffer += socket->readAll();
        const int headerEnd = buffer.indexOf("\r\n\r\n");
        if (headerEnd < 0) {
            return;
        }
        const QList<QByteArray> lines = buffer.left(headerEnd).split('\n');
        if (lines.isEmpty()) {
            return;
        }
        int contentLength = 0;
        for (int index = 1; index < lines.size(); ++index) {
            const QByteArray line = lines.at(index).trimmed();
            if (line.toLower().startsWith("content-length:")) {
                contentLength = line.mid(line.indexOf(':') + 1).trimmed().toInt();
            }
        }
        if (buffer.size() < headerEnd + 4 + contentLength) {
            return;
        }

        const QList<QByteArray> requestLine = lines.first().trimmed().split(' ');
        if (requestLine.size() < 2) {
            send(socket, 404, QByteArrayLiteral("{\"code\":\"not_found\",\"message\":\"Not found.\"}"));
            buffers_.remove(socket);
            return;
        }
        const QByteArray method = requestLine.at(0);
        const QString path = QUrl(QString::fromUtf8(requestLine.at(1))).path();

        if (path == QStringLiteral("/v1/auth/challenges")) {
            send(socket, 201, QByteArrayLiteral("{\"id\":\"cccccccc-cccc-4ccc-8ccc-cccccccccccc\",\"nonce\":\"bm9uY2U\"}"));
        } else if (path == QStringLiteral("/v1/auth/join")) {
            const QJsonObject session{
                {QStringLiteral("token"), QStringLiteral("demo-token")},
                {QStringLiteral("account"), accountSummary(kAliceId, QStringLiteral("Alice"))}};
            send(socket, 201, QJsonDocument(session).toJson(QJsonDocument::Compact));
        } else if (method == QByteArrayLiteral("GET") && path == QStringLiteral("/v1/friends")) {
            QJsonArray items;
            const QList<QPair<QString, QString>> friends = {
                {kBobId, QStringLiteral("Bob")},
                {kCarolId, QStringLiteral("Carol")},
                {kLeoId, QStringLiteral("Leo")}
            };
            int index = 0;
            for (const auto& friendPair : friends) {
                QJsonObject item;
                item.insert(QStringLiteral("id"), QStringLiteral("11111111-1111-4111-8111-11111111110%1").arg(index + 1));
                item.insert(QStringLiteral("friend"), accountSummary(friendPair.first, friendPair.second));
                item.insert(QStringLiteral("friendsSince"), QStringLiteral("2026-12-0%1T10:00:00Z").arg(index + 2));
                items.append(item);
                ++index;
            }
            QJsonObject response;
            response.insert(QStringLiteral("items"), items);
            send(socket, 200, QJsonDocument(response).toJson(QJsonDocument::Compact));
        } else if (method == QByteArrayLiteral("GET") && path == QStringLiteral("/v1/invitations")) {
            QJsonObject invitation;
            invitation.insert(QStringLiteral("id"), QStringLiteral("eeeeeeee-eeee-4eee-8eee-eeeeeeeeeeee"));
            invitation.insert(QStringLiteral("code"), QStringLiteral("DEMO-7K2P"));
            invitation.insert(QStringLiteral("status"), QStringLiteral("active"));
            invitation.insert(QStringLiteral("createdAt"), QStringLiteral("2026-12-17T09:00:00Z"));
            invitation.insert(QStringLiteral("expiresAt"), QStringLiteral("2026-12-18T09:00:00Z"));
            QJsonObject response;
            response.insert(QStringLiteral("items"), QJsonArray{invitation});
            send(socket, 200, QJsonDocument(response).toJson(QJsonDocument::Compact));
        } else if (method == QByteArrayLiteral("GET") && path == QStringLiteral("/v1/blocks")) {
            send(socket, 200, QByteArrayLiteral("{\"items\":[]}"));
        } else if (method == QByteArrayLiteral("GET") && path == QStringLiteral("/v1/posts/sent")) {
            QJsonArray items;
            for (const DemoPost& post : sentPosts_) {
                QJsonObject item;
                item.insert(QStringLiteral("id"), post.id);
                item.insert(QStringLiteral("recipient"), accountSummary(post.senderId, post.senderName));
                item.insert(QStringLiteral("createdAt"), post.createdAt);
                item.insert(QStringLiteral("expiresAt"), expiresAt(post));
                item.insert(QStringLiteral("notePreview"), post.previewText);
                item.insert(QStringLiteral("media"), mediaValue(post));
                items.append(item);
            }
            QJsonObject response;
            response.insert(QStringLiteral("items"), items);
            response.insert(QStringLiteral("nextCursor"), QJsonValue(QJsonValue::Null));
            send(socket, 200, QJsonDocument(response).toJson(QJsonDocument::Compact));
        } else if (method == QByteArrayLiteral("GET") && path == QStringLiteral("/v1/posts/received")) {
            QJsonArray items;
            for (const DemoPost& post : posts_) {
                QJsonObject item;
                item.insert(QStringLiteral("id"), post.id);
                item.insert(QStringLiteral("sender"), accountSummary(post.senderId, post.senderName));
                item.insert(QStringLiteral("createdAt"), post.createdAt);
                item.insert(QStringLiteral("expiresAt"), expiresAt(post));
                item.insert(QStringLiteral("notePreview"), post.previewText);
                item.insert(QStringLiteral("media"), mediaValue(post));
                items.append(item);
            }
            QJsonObject response;
            response.insert(QStringLiteral("items"), items);
            response.insert(QStringLiteral("nextCursor"), QJsonValue(QJsonValue::Null));
            send(socket, 200, QJsonDocument(response).toJson(QJsonDocument::Compact));
        } else if (method == QByteArrayLiteral("POST") && path == QStringLiteral("/v1/posts")) {
            QJsonObject created;
            created.insert(QStringLiteral("id"), QStringLiteral("ffffffff-ffff-4fff-8fff-ffffffffffff"));
            send(socket, 201, QJsonDocument(created).toJson(QJsonDocument::Compact));
        } else if (method == QByteArrayLiteral("POST") && path.startsWith(QStringLiteral("/v1/posts/"))
                   && (path.endsWith(QStringLiteral("/hide")) || path.endsWith(QStringLiteral("/retract")))) {
            send(socket, 204, QByteArray());
        } else if (method == QByteArrayLiteral("GET") && path.startsWith(QStringLiteral("/v1/posts/"))
                   && path.endsWith(QStringLiteral("/preview"))) {
            const QString id = path.mid(QStringLiteral("/v1/posts/").size(), path.size() - QStringLiteral("/v1/posts/").size() - QStringLiteral("/preview").size());
            if (!previewBytes_.contains(id)) {
                send(socket, 404, QByteArrayLiteral("{\"code\":\"post_not_found\",\"message\":\"Post not found.\"}"));
            } else {
                send(socket, 200, previewBytes_.value(id), QByteArrayLiteral("image/png"));
            }
        } else if (method == QByteArrayLiteral("GET") && path.startsWith(QStringLiteral("/v1/posts/"))
                   && path.endsWith(QStringLiteral("/media"))) {
            const QString id = path.mid(QStringLiteral("/v1/posts/").size(), path.size() - QStringLiteral("/v1/posts/").size() - QStringLiteral("/media").size());
            if (!mediaBytes_.contains(id)) {
                send(socket, 404, QByteArrayLiteral("{\"code\":\"post_not_found\",\"message\":\"Post not found.\"}"));
            } else {
                send(socket, 200, mediaBytes_.value(id), mediaTypes_.value(id));
            }
        } else if (method == QByteArrayLiteral("GET") && path.startsWith(QStringLiteral("/v1/posts/"))) {
            const QString id = path.mid(QStringLiteral("/v1/posts/").size());
            const DemoPost* post = postById(id);
            const bool sent = id.startsWith(QStringLiteral("sent-"));
            if (!post) {
                send(socket, 404, QByteArrayLiteral("{\"code\":\"post_not_found\",\"message\":\"Post not found.\"}"));
            } else {
                QJsonObject detail;
                detail.insert(QStringLiteral("id"), post->id);
                const QJsonObject person = accountSummary(post->senderId, post->senderName);
                const QJsonObject alice = accountSummary(kAliceId, QStringLiteral("Alice"));
                detail.insert(QStringLiteral("sender"), sent ? alice : person);
                detail.insert(QStringLiteral("recipient"), sent ? person : alice);
                detail.insert(QStringLiteral("note"), sent ? post->previewText : post->fullNote);
                detail.insert(QStringLiteral("createdAt"), post->createdAt);
                detail.insert(QStringLiteral("expiresAt"), expiresAt(*post));
                detail.insert(QStringLiteral("media"), mediaValue(*post));
                send(socket, 200, QJsonDocument(detail).toJson(QJsonDocument::Compact));
            }
        } else {
            send(socket, 404, QByteArrayLiteral("{\"code\":\"not_found\",\"message\":\"Not found.\"}"));
        }
        buffers_.remove(socket);
    }

    QTcpServer server_;
    QMap<QTcpSocket*, QByteArray> buffers_;
    QList<DemoPost> posts_;
    QList<DemoPost> sentPosts_;
    QHash<QString, QByteArray> previewBytes_;
    QHash<QString, QByteArray> mediaBytes_;
    QHash<QString, QByteArray> mediaTypes_;
};

namespace {

bool waitFor(const std::function<bool()>& condition, int timeoutMs = 8000)
{
    QElapsedTimer timer;
    timer.start();
    while (!condition()) {
        if (timer.elapsed() >= timeoutMs) {
            return false;
        }
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
        QThread::msleep(10);
    }
    return true;
}

void pump(int milliseconds)
{
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < milliseconds) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        QThread::msleep(10);
    }
}

QQuickItem* findItem(QQuickItem* parent, const QString& objectName)
{
    if (parent->objectName() == objectName) {
        return parent;
    }
    for (QQuickItem* child : parent->childItems()) {
        if (QQuickItem* found = findItem(child, objectName)) {
            return found;
        }
    }
    return nullptr;
}

bool clickButton(QQuickWindow* window, const QString& objectName)
{
    auto* item = findItem(window->contentItem(), objectName);
    if (!item || !item->isVisible() || !item->isEnabled()) {
        qWarning() << "capture: control unavailable" << objectName;
        return false;
    }
    if (QMetaObject::invokeMethod(item, "clicked")) {
        return true;
    }
    if (window->isExposed()) {
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, item->mapToScene(item->boundingRect().center()).toPoint());
        return true;
    }
    return false;
}

bool saveScreenshot(QQuickWindow* window, const QString& directory, const QString& fileName)
{
    window->update();
    pump(120);
    const QImage image = window->grabWindow();
    if (image.isNull() || image.width() == 0 || image.height() == 0) {
        qWarning() << "capture: grabWindow returned an empty image for" << fileName;
        return false;
    }
    const QImage rgb = image.convertToFormat(QImage::Format_RGB32);
    QSet<QRgb> colors;
    const int stepX = qMax(1, rgb.width() / 32);
    const int stepY = qMax(1, rgb.height() / 64);
    for (int y = 0; y < rgb.height(); y += stepY) {
        for (int x = 0; x < rgb.width(); x += stepX) {
            colors.insert(rgb.pixel(x, y));
        }
    }
    if (colors.size() < 4) {
        qWarning() << "capture: image appears blank for" << fileName;
        return false;
    }
    const QString path = QDir(directory).filePath(fileName);
    if (!image.save(path, "PNG")) {
        qWarning() << "capture: failed to save" << path;
        return false;
    }
    qInfo().noquote() << "captured" << fileName << image.width() << "x" << image.height();
    return true;
}

bool waitForDetail(ApiClient* api, const QString& postId)
{
    bool ready = false;
    const QMetaObject::Connection connection = QObject::connect(api, &ApiClient::postDetailReady, [&ready, &postId](const QString& id, const QVariantMap&) {
        if (id == postId) {
            ready = true;
        }
    });
    const bool ok = waitFor([&ready]() { return ready; }, 6000);
    QObject::disconnect(connection);
    return ok;
}

}

int captureDemo(QObject* root, ApiClient* api, BoardModel* board, BoardModel* sentBoard, const QString& outputDir)
{
    auto* window = qobject_cast<QQuickWindow*>(root);
    if (!window || !api || !board || !sentBoard) {
        qWarning() << "capture: missing window, api or board";
        return 1;
    }
    if (!QDir().mkpath(outputDir)) {
        qWarning() << "capture: cannot create output directory" << outputDir;
        return 1;
    }

    if (!waitFor([window]() { return window->isExposed(); }, 5000)) {
        qWarning() << "capture: window was not exposed";
    }
    auto* grid = window->findChild<QQuickItem*>(QStringLiteral("grid"));
    if (!grid || !waitFor([grid]() { return grid->property("count").toInt() == 4; }, 5000)) {
        qWarning() << "capture: sample board did not load";
        return 1;
    }
    pump(300);
    if (!saveScreenshot(window, outputDir, QStringLiteral("01-welcome-board.png"))) {
        return 1;
    }

    if (!clickButton(window, QStringLiteral("accountButton"))) {
        qWarning() << "capture: could not open the join screen";
        return 1;
    }
    window->findChild<QQuickItem*>(QStringLiteral("joinCode"))->setProperty("text", QStringLiteral("https://board.example/join#DEMO-7K2P"));
    window->findChild<QQuickItem*>(QStringLiteral("nickname"))->setProperty("text", QStringLiteral("Alice"));
    pump(200);
    if (!saveScreenshot(window, outputDir, QStringLiteral("10-join.png"))) {
        return 1;
    }

    DemoApiServer server;
    if (!server.listen()) {
        qWarning() << "capture: demo server failed to listen";
        return 1;
    }
    api->join(server.url(), QStringLiteral("DEMO-7K2P"), QStringLiteral("Alice"));
    if (!waitFor([api, board]() {
            return api->signedIn() && board->posts().size() == 6 && !board->loading();
        }, 8000)) {
        qWarning() << "capture: sign-in did not load the demo board";
        return 1;
    }
    if (!waitFor([board]() {
            for (const QVariant& value : board->posts()) {
                const QVariantMap post = value.toMap();
                if (!post.value(QStringLiteral("media")).toMap().isEmpty()
                    && !post.value(QStringLiteral("preview")).toString().startsWith(QStringLiteral("data:image/"))) {
                    return false;
                }
            }
            return true;
        }, 8000)) {
        qWarning() << "capture: previews did not finish loading";
        return 1;
    }
    if (!waitFor([window, grid]() { return grid->property("count").toInt() == 6 && window->isVisible(); }, 5000)) {
        qWarning() << "capture: grid did not update";
        return 1;
    }
    pump(400);
    if (!saveScreenshot(window, outputDir, QStringLiteral("02-my-board.png"))) {
        return 1;
    }

    auto* gif = window->findChild<QQuickItem*>(QStringLiteral("gif"));
    auto* playback = window->findChild<QQuickItem*>(QStringLiteral("playback"));
    if (!gif || !playback) {
        qWarning() << "capture: viewer controls not found";
        return 1;
    }
    board->setSelected(0);
    if (!waitForDetail(api, QStringLiteral("post-1"))) {
        qWarning() << "capture: GIF post detail did not load";
        return 1;
    }
    if (!waitFor([board, gif, playback]() {
            const QVariantMap post = board->posts().value(0).toMap();
            return post.value(QStringLiteral("gif")).toString().startsWith(QStringLiteral("data:image/gif"))
                && post.value(QStringLiteral("note")).toString().contains(QStringLiteral("three tries"))
                && gif->isVisible() && playback->isVisible()
                && gif->property("frameCount").toInt() == 3
                && gif->property("currentFrame").toInt() > 0;
        }, 8000)) {
        qWarning() << "capture: GIF viewer did not become ready";
        return 1;
    }
    pump(150);
    if (!saveScreenshot(window, outputDir, QStringLiteral("03-gif-viewer.png"))) {
        return 1;
    }

    bool noteDetailReady = false;
    const QMetaObject::Connection noteConnection = QObject::connect(api, &ApiClient::postDetailReady, [&noteDetailReady](const QString& id, const QVariantMap&) {
        if (id == QStringLiteral("post-3")) {
            noteDetailReady = true;
        }
    });
    board->setSelected(2);
    if (!waitFor([board, gif, &noteDetailReady]() {
            return noteDetailReady && board->selected() == 2 && !gif->isVisible()
                && board->posts().value(2).toMap().value(QStringLiteral("sender")).toString() == QStringLiteral("Leo");
        }, 6000)) {
        qWarning() << "capture: note viewer did not become ready";
        return 1;
    }
    QObject::disconnect(noteConnection);
    pump(200);
    if (!saveScreenshot(window, outputDir, QStringLiteral("04-note-viewer.png"))) {
        return 1;
    }

    if (!clickButton(window, QStringLiteral("back")) || !waitFor([board]() { return board->selected() == -1; }, 4000)) {
        qWarning() << "capture: could not close the viewer";
        return 1;
    }
    if (!clickButton(window, QStringLiteral("nav-sent"))
        || !waitFor([sentBoard]() {
            return sentBoard->count() == 2
                && !sentBoard->posts().value(0).toMap().value(QStringLiteral("preview")).toString().isEmpty();
        }, 5000)) {
        qWarning() << "capture: sent screen did not load";
        return 1;
    }
    pump(250);
    if (!saveScreenshot(window, outputDir, QStringLiteral("08-sent.png"))) {
        return 1;
    }
    sentBoard->setSelected(0);
    if (!waitFor([sentBoard]() { return !sentBoard->current().value(QStringLiteral("image")).toString().isEmpty(); }, 5000)
        || !clickButton(window, QStringLiteral("postAction"))) {
        qWarning() << "capture: retract confirmation did not open";
        return 1;
    }
    pump(400);
    if (!saveScreenshot(window, outputDir, QStringLiteral("09-retract.png"))) {
        return 1;
    }
    if (!clickButton(window, QStringLiteral("confirmCancel")) || !clickButton(window, QStringLiteral("back"))) {
        qWarning() << "capture: could not close the retract confirmation";
        return 1;
    }
    pump(300);
    if (!clickButton(window, QStringLiteral("nav-friends"))
        || !waitFor([window, api]() {
            return window->property("screen").toString() == QStringLiteral("friends")
                && api->friends().size() == 3 && api->invitations().size() == 1;
        }, 6000)) {
        qWarning() << "capture: friends screen did not load";
        return 1;
    }
    pump(250);
    if (!saveScreenshot(window, outputDir, QStringLiteral("05-friends.png"))) {
        return 1;
    }
    auto* qr = window->findChild<QQuickItem*>(QStringLiteral("toggleQr"));
    if (!qr) {
        // Repeater items are only reachable through the visual tree.
        const std::function<QQuickItem*(QQuickItem*)> search = [&search](QQuickItem* parent) -> QQuickItem* {
            if (parent->objectName() == QStringLiteral("toggleQr")) {
                return parent;
            }
            for (QQuickItem* child : parent->childItems()) {
                if (QQuickItem* found = search(child)) {
                    return found;
                }
            }
            return nullptr;
        };
        qr = search(window->contentItem());
    }
    if (!qr) {
        qWarning() << "capture: no invite to show";
        return 1;
    }
    QMetaObject::invokeMethod(qr, "clicked");
    for (QQuickItem* parent = qr; parent; parent = parent->parentItem()) {
        if (parent->inherits("QQuickFlickable")) {
            pump(200);
            parent->setProperty("contentY", parent->property("contentHeight").toReal() - parent->height());
            break;
        }
    }
    pump(300);
    if (!saveScreenshot(window, outputDir, QStringLiteral("11-invite-qr.png"))) {
        return 1;
    }

    if (!clickButton(window, QStringLiteral("nav-compose"))
        || !waitFor([window]() { return window->property("screen").toString() == QStringLiteral("compose"); }, 4000)) {
        qWarning() << "capture: compose screen did not open";
        return 1;
    }
    auto* recipient = window->findChild<QQuickItem*>(QStringLiteral("recipient"));
    auto* note = window->findChild<QQuickItem*>(QStringLiteral("note"));
    if (!recipient || !note) {
        qWarning() << "capture: compose fields not found";
        return 1;
    }
    if (!waitFor([recipient]() { return recipient->property("count").toInt() == 3; }, 4000)) {
        qWarning() << "capture: recipient list did not populate";
        return 1;
    }
    QMetaObject::invokeMethod(window->findChild<QQuickItem*>(QStringLiteral("composeScreen")),
        "chooseRecipient", Q_ARG(QVariant, QVariant(kBobId)));
    note->setProperty("text", QStringLiteral("Meet me for coffee at eleven by the river. I will bring the blue notebook."));
    if (!waitFor([recipient]() { return recipient->property("displayText").toString() == QStringLiteral("To Bob"); }, 3000)) {
        qWarning() << "capture: recipient was not selected";
        return 1;
    }
    pump(120);
    if (!clickButton(window, QStringLiteral("sendPost"))
        || !waitFor([api]() { return api->sendStatus() == QStringLiteral("success"); }, 6000)) {
        qWarning() << "capture: post was not delivered";
        return 1;
    }
    pump(220);
    if (!saveScreenshot(window, outputDir, QStringLiteral("06-compose.png"))) {
        return 1;
    }

    if (!clickButton(window, QStringLiteral("nav-account"))
        || !waitFor([window, api]() {
            return window->property("screen").toString() == QStringLiteral("account")
                && api->signedIn() && api->invitations().size() == 1;
        }, 5000)) {
        qWarning() << "capture: account screen did not open";
        return 1;
    }
    pump(250);
    if (!saveScreenshot(window, outputDir, QStringLiteral("07-account.png"))) {
        return 1;
    }
    return 0;
}
