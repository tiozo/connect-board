#include "BoardModel.h"

#include <QByteArray>
#include <QDateTime>

#include <algorithm>

BoardModel::BoardModel(ApiClient* api, Feed feed, QObject* parent)
    : QObject(parent)
    , api_(api)
    , feed_(feed)
{
    connect(this, &BoardModel::selectedChanged, this, &BoardModel::navigationChanged);
    connect(this, &BoardModel::postsChanged, this, &BoardModel::navigationChanged);
    connect(this, &BoardModel::stateChanged, this, &BoardModel::navigationChanged);

    expiryTimer_.setSingleShot(true);
    connect(&expiryTimer_, &QTimer::timeout, this, &BoardModel::removeExpired);
    if (feed_ == Feed::Received) {
        setSamplePosts();
    }
    if (!api_) {
        return;
    }

    connect(api_, &ApiClient::accountChanged, this, &BoardModel::handleAccountChanged);
    connect(api_, feed_ == Feed::Sent ? &ApiClient::sentPage : &ApiClient::receivedPage, this, &BoardModel::handlePage);
    connect(api_, &ApiClient::previewReady, this, &BoardModel::handlePreviewReady);
    connect(api_, &ApiClient::mediaReady, this, &BoardModel::handleMediaReady);
    connect(api_, &ApiClient::postDetailReady, this, &BoardModel::handlePostDetail);
    connect(api_, &ApiClient::postHidden, this, &BoardModel::removePost);
    connect(api_, &ApiClient::postRetracted, this, &BoardModel::removePost);
    connect(api_, &ApiClient::postUnavailable, this, &BoardModel::removePost);
    connect(api_, &ApiClient::relationshipsChanged, this, &BoardModel::refresh);
    connect(api_, &ApiClient::errorOccurred, this, [this](const QString& operation, const QString&, const QString& message) {
        if (operation != (feed_ == Feed::Sent ? QStringLiteral("sent") : QStringLiteral("received"))) {
            return;
        }
        setError(message);
        finishLoading();
    });
    if (feed_ == Feed::Sent) {
        connect(api_, &ApiClient::sendSucceeded, this, &BoardModel::refresh);
    }
}

void BoardModel::setSamplePosts()
{
    const auto gif = QByteArray::fromHex(
        "47494638396103000100800000233c37ff805e21ff0b4e45545343415045322e300301000000"
        "21f90400190000002c00000000030001000002030c411400"
        "21f90400190000002c000000000300010000020304431400"
        "21f90400190000002c000000000300010000020304c114003b");
    QVariantList samples = {
        QVariantMap{{QStringLiteral("sender"), QStringLiteral("Mira")},
                    {QStringLiteral("time"), QStringLiteral("10:42")},
                    {QStringLiteral("note"), QStringLiteral("Follow the square")},
                    {QStringLiteral("gif"), QStringLiteral("data:image/gif;base64,") + QString::fromLatin1(gif.toBase64())}},
        QVariantMap{{QStringLiteral("sender"), QStringLiteral("Leo")},
                    {QStringLiteral("time"), QStringLiteral("09:18")},
                    {QStringLiteral("note"), QStringLiteral("Coffee by the river at noon?")}},
        QVariantMap{{QStringLiteral("sender"), QStringLiteral("Ana")},
                    {QStringLiteral("time"), QStringLiteral("08:54")},
                    {QStringLiteral("note"), QStringLiteral("I found your blue notebook!")}},
        QVariantMap{{QStringLiteral("sender"), QStringLiteral("Mira")},
                    {QStringLiteral("time"), QStringLiteral("07:12")},
                    {QStringLiteral("note"), QStringLiteral("First snow of the year.")}}
    };
    for (QVariant& sample : samples) {
        QVariantMap post = sample.toMap();
        post.insert(QStringLiteral("title"), post.value(QStringLiteral("sender")));
        sample = post;
    }
    posts_.reset(samples);
}

void BoardModel::handleAccountChanged()
{
    const bool nowSignedIn = api_->signedIn();
    if (nowSignedIn == hadSignedIn_) {
        return;
    }
    hadSignedIn_ = nowSignedIn;
    nextCursor_.clear();
    pendingNextAfterLoad_ = false;
    loading_ = false;
    replacing_ = false;
    refreshQueued_ = false;
    setCurrent(-1);
    posts_.reset({});
    setError(QString());
    emit postsChanged();
    emit stateChanged();
    emit signedInChanged();
    if (nowSignedIn) {
        refresh();
    }
}

void BoardModel::setCurrent(int index)
{
    if (index == current_) {
        return;
    }
    current_ = index;
    emit selectedChanged();
    emit currentChanged();
}

void BoardModel::setError(const QString& message)
{
    if (error_ == message) {
        return;
    }
    error_ = message;
    emit errorMessageChanged();
}

void BoardModel::setSelected(int index)
{
    if (index < -1 || index >= posts_.size() || index == current_) {
        return;
    }
    if (index >= 0 && signedIn()) {
        const QVariantMap post = posts_.at(index);
        const QString postId = post.value(QStringLiteral("id")).toString();
        setCurrent(index);
        api_->fetchPost(postId);
        if (!post.value(QStringLiteral("media")).toMap().isEmpty()) {
            if (post.value(QStringLiteral("preview")).toString().isEmpty()) {
                api_->fetchPreview(postId);
            }
            api_->fetchMedia(postId);
        }
        return;
    }
    setCurrent(index);
}

void BoardModel::requestPage(const QString& cursor)
{
    loading_ = true;
    emit stateChanged();
    if (feed_ == Feed::Sent) {
        api_->loadSent(cursor);
    } else {
        api_->loadReceived(cursor);
    }
}

void BoardModel::loadMore()
{
    if (loading_ || nextCursor_.isEmpty() || !signedIn()) {
        return;
    }
    requestPage(nextCursor_);
}

void BoardModel::refresh()
{
    if (!signedIn()) {
        return;
    }
    if (loading_) {
        // The page in flight may predate whatever prompted this refresh.
        refreshQueued_ = true;
        return;
    }
    setCurrent(-1);
    pendingNextAfterLoad_ = false;
    replacing_ = true;
    setError(QString());
    requestPage(QString());
}

void BoardModel::finishLoading()
{
    loading_ = false;
    replacing_ = false;
    pendingNextAfterLoad_ = false;
    emit stateChanged();
    if (refreshQueued_) {
        refreshQueued_ = false;
        refresh();
    }
}

void BoardModel::nextPost()
{
    if (current_ < 0) {
        return;
    }
    if (current_ + 1 < posts_.size()) {
        setSelected(current_ + 1);
        return;
    }
    if (hasMore()) {
        pendingNextAfterLoad_ = true;
        loadMore();
    }
}

void BoardModel::previousPost()
{
    if (current_ > 0) {
        setSelected(current_ - 1);
    }
}

void BoardModel::hideSelected()
{
    if (current_ >= 0 && signedIn() && feed_ == Feed::Received) {
        api_->hidePost(current().value(QStringLiteral("id")).toString());
    }
}

void BoardModel::retractSelected()
{
    if (current_ >= 0 && signedIn() && feed_ == Feed::Sent) {
        api_->retractPost(current().value(QStringLiteral("id")).toString());
    }
}

bool BoardModel::sameFirstPage(const QVariantList& items) const
{
    if (items.size() != posts_.size()) {
        return false;
    }
    for (int row = 0; row < posts_.size(); ++row) {
        if (items.at(row).toMap().value(QStringLiteral("id")) != posts_.at(row).value(QStringLiteral("id"))) {
            return false;
        }
    }
    return true;
}

void BoardModel::handlePage(const QVariantList& items, const QString& nextCursor)
{
    if (refreshQueued_) {
        finishLoading();
        return;
    }

    const int previousSize = posts_.size();
    const bool openNext = pendingNextAfterLoad_;
    const bool unchanged = replacing_ && sameFirstPage(items);
    if (!unchanged) {
        QVariantList added;
        for (const QVariant& value : items) {
            QVariantMap item = value.toMap();
            const QString id = item.value(QStringLiteral("id")).toString();
            if (id.isEmpty() || (!replacing_ && indexOfPost(id) >= 0)) {
                continue;
            }
            item.insert(QStringLiteral("title"), feed_ == Feed::Sent
                ? QStringLiteral("To ") + item.value(QStringLiteral("recipient")).toString()
                : item.value(QStringLiteral("sender")).toString());
            item.insert(QStringLiteral("preview"), QString());
            item.insert(QStringLiteral("image"), QString());
            item.insert(QStringLiteral("gif"), QString());
            added.append(item);
        }
        if (replacing_) {
            setCurrent(-1);
            posts_.reset(added);
        } else {
            posts_.append(added);
        }
        emit postsChanged();
    }
    nextCursor_ = nextCursor;
    setError(QString());
    finishLoading();
    removeExpired();

    for (const QVariant& value : items) {
        const QVariantMap item = value.toMap();
        const QString id = item.value(QStringLiteral("id")).toString();
        const int row = indexOfPost(id);
        if (row >= 0 && !item.value(QStringLiteral("media")).toMap().isEmpty()
            && posts_.at(row).value(QStringLiteral("preview")).toString().isEmpty()) {
            api_->fetchPreview(id);
        }
    }
    if (openNext && current_ >= 0 && posts_.size() > previousSize) {
        setSelected(previousSize);
    }
}

void BoardModel::handlePreviewReady(const QString& postId, const QString& dataUrl)
{
    updatePost(postId, [&dataUrl](QVariantMap& post) {
        post.insert(QStringLiteral("preview"), dataUrl);
    });
}

void BoardModel::handleMediaReady(const QString& postId, const QString& contentType, const QString& dataUrl)
{
    updatePost(postId, [&contentType, &dataUrl](QVariantMap& post) {
        const bool gif = contentType.startsWith(QStringLiteral("image/gif"));
        post.insert(gif ? QStringLiteral("gif") : QStringLiteral("image"), dataUrl);
    });
}

void BoardModel::handlePostDetail(const QString& postId, const QVariantMap& detail)
{
    updatePost(postId, [&detail](QVariantMap& post) { post.insert(detail); });
}

void BoardModel::removePost(const QString& postId)
{
    const int index = indexOfPost(postId);
    if (index < 0) {
        return;
    }
    const bool wasSelected = current_ == index;
    if (wasSelected) {
        setCurrent(-1);
    }
    posts_.remove(index);
    api_->forgetPost(postId);
    if (!wasSelected && current_ > index) {
        --current_;
        emit selectedChanged();
    }
    emit postsChanged();
}

// The server refuses expired posts by itself. This clears what is already on the screen.
void BoardModel::removeExpired()
{
    const QDateTime now = QDateTime::currentDateTimeUtc();
    QDateTime next;
    for (int row = posts_.size() - 1; row >= 0; --row) {
        const QVariantMap post = posts_.at(row);
        const QDateTime expiresAt = post.value(QStringLiteral("expiresAt")).toDateTime();
        if (!expiresAt.isValid()) {
            continue;
        }
        if (expiresAt <= now) {
            removePost(post.value(QStringLiteral("id")).toString());
        } else if (!next.isValid() || expiresAt < next) {
            next = expiresAt;
        }
    }
    if (next.isValid()) {
        expiryTimer_.start(static_cast<int>(std::clamp<qint64>(now.msecsTo(next), 1, 24 * 60 * 60 * 1000)));
    } else {
        expiryTimer_.stop();
    }
}

void BoardModel::updatePost(const QString& postId, const std::function<void(QVariantMap&)>& updater)
{
    const int index = indexOfPost(postId);
    if (index < 0) {
        return;
    }
    QVariantMap post = posts_.at(index);
    updater(post);
    posts_.replace(index, post);
    emit postsChanged();
    if (index == current_) {
        emit currentChanged();
    }
}

int BoardModel::indexOfPost(const QString& postId) const
{
    for (int index = 0; index < posts_.size(); ++index) {
        if (posts_.at(index).value(QStringLiteral("id")).toString() == postId) {
            return index;
        }
    }
    return -1;
}
