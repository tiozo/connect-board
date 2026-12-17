#include "BoardModel.h"

#include <QByteArray>

BoardModel::BoardModel(ApiClient* api, QObject* parent)
    : QObject(parent)
    , api_(api)
{
    setSamplePosts();

    if (!api_) {
        return;
    }

    connect(api_, &ApiClient::accountChanged, this, [this]() {
        const bool nowSignedIn = api_->signedIn();
        if (nowSignedIn && !hadSignedIn_) {
            hadSignedIn_ = true;
            clearPosts();
            current_ = -1;
            error_.clear();
            emit selectedChanged();
            emit errorMessageChanged();
            emit signedInChanged();
            refresh();
        } else if (!nowSignedIn && hadSignedIn_) {
            hadSignedIn_ = false;
            clearPosts();
            current_ = -1;
            nextCursor_.clear();
            pendingNextAfterLoad_ = false;
            error_.clear();
            emit selectedChanged();
            emit errorMessageChanged();
            emit signedInChanged();
        }
    });

    connect(api_, &ApiClient::receivedPage, this, &BoardModel::handleReceivedPage);
    connect(api_, &ApiClient::previewReady, this, &BoardModel::handlePreviewReady);
    connect(api_, &ApiClient::mediaReady, this, &BoardModel::handleMediaReady);
    connect(api_, &ApiClient::postDetailReady, this, &BoardModel::handlePostDetail);
    connect(api_, &ApiClient::postHidden, this, &BoardModel::removePost);
    connect(api_, &ApiClient::postRetracted, this, &BoardModel::removePost);
    connect(api_, &ApiClient::errorOccurred, this, [this](const QString& operation, const QString&, const QString& message) {
        if (operation == QStringLiteral("received") || operation == QStringLiteral("sent")) {
            loading_ = false;
            pendingNextAfterLoad_ = false;
            emit stateChanged();
        }
        error_ = message;
        emit errorMessageChanged();
    });
    connect(api_, &ApiClient::sendSucceeded, this, [this](const QString&, bool) {
        error_.clear();
        emit errorMessageChanged();
    });
}

void BoardModel::setSamplePosts()
{
    const auto gif = QByteArray::fromHex(
        "47494638396103000100800000233c37ff805e21ff0b4e45545343415045322e300301000000"
        "21f90400190000002c00000000030001000002030c411400"
        "21f90400190000002c000000000300010000020304431400"
        "21f90400190000002c000000000300010000020304c114003b");
    posts_ = {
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
}

void BoardModel::clearPosts()
{
    posts_.clear();
    loading_ = false;
    emit postsChanged();
    emit stateChanged();
}

void BoardModel::setSelected(int index)
{
    if (index < -1 || index >= posts_.size() || index == current_) {
        return;
    }
    current_ = index;
    if (current_ >= 0 && api_ && api_->signedIn()) {
        const QVariantMap post = posts_.at(current_).toMap();
        const QString postId = post.value(QStringLiteral("id")).toString();
        const QVariantMap media = post.value(QStringLiteral("media")).toMap();
        if (!postId.isEmpty()) {
            api_->fetchPost(postId);
            if (!media.isEmpty()) {
                if (post.value(QStringLiteral("preview")).toString().isEmpty()) {
                    api_->fetchPreview(postId);
                }
                api_->fetchMedia(postId);
            }
        }
    }
    emit selectedChanged();
}

void BoardModel::loadMore()
{
    if (loading_ || nextCursor_.isEmpty() || !api_ || !api_->signedIn()) {
        return;
    }
    loading_ = true;
    emit stateChanged();
    api_->loadReceived(nextCursor_);
}

void BoardModel::refresh()
{
    if (!api_ || !api_->signedIn()) {
        return;
    }
    if (current_ != -1) {
        current_ = -1;
        emit selectedChanged();
    }
    posts_.clear();
    nextCursor_.clear();
    pendingNextAfterLoad_ = false;
    error_.clear();
    loading_ = true;
    emit postsChanged();
    emit errorMessageChanged();
    emit stateChanged();
    api_->loadReceived();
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
    if (hasMore() && !loading_) {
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
    if (current_ < 0 || !api_ || !api_->signedIn()) {
        return;
    }
    const QString postId = posts_.at(current_).toMap().value(QStringLiteral("id")).toString();
    if (!postId.isEmpty()) {
        api_->hidePost(postId);
    }
}

void BoardModel::retractSelected()
{
    if (current_ < 0 || !api_ || !api_->signedIn()) {
        return;
    }
    const QString postId = posts_.at(current_).toMap().value(QStringLiteral("id")).toString();
    if (!postId.isEmpty()) {
        api_->retractPost(postId);
    }
}

void BoardModel::signOut()
{
    if (api_) {
        api_->signOut();
    }
}

void BoardModel::handleReceivedPage(const QVariantList& items, const QString& nextCursor)
{
    const int previousSize = posts_.size();
    for (const QVariant& value : items) {
        QVariantMap item = value.toMap();
        const QString id = item.value(QStringLiteral("id")).toString();
        if (id.isEmpty()) {
            continue;
        }
        bool duplicate = false;
        for (const QVariant& existing : posts_) {
            if (existing.toMap().value(QStringLiteral("id")).toString() == id) {
                duplicate = true;
                break;
            }
        }
        if (duplicate) {
            continue;
        }
        item.insert(QStringLiteral("preview"), item.value(QStringLiteral("preview")).toString());
        item.insert(QStringLiteral("image"), QString());
        item.insert(QStringLiteral("gif"), QString());
        posts_.append(item);
        if (!item.value(QStringLiteral("media")).toMap().isEmpty()) {
            api_->fetchPreview(id);
        }
    }
    nextCursor_ = nextCursor;
    loading_ = false;
    error_.clear();
    emit postsChanged();
    emit errorMessageChanged();
    emit stateChanged();
    if (pendingNextAfterLoad_ && posts_.size() > previousSize) {
        pendingNextAfterLoad_ = false;
        setSelected(previousSize);
    } else {
        pendingNextAfterLoad_ = false;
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
        if (contentType.startsWith(QStringLiteral("image/gif"))) {
            post.insert(QStringLiteral("gif"), dataUrl);
        } else {
            post.insert(QStringLiteral("image"), dataUrl);
        }
        post.insert(QStringLiteral("mediaLoaded"), true);
    });
}

void BoardModel::handlePostDetail(const QString& postId, const QVariantMap& post)
{
    updatePost(postId, [&post](QVariantMap& existing) {
        for (auto iterator = post.constBegin(); iterator != post.constEnd(); ++iterator) {
            if (iterator.key() == QStringLiteral("media") && existing.value(QStringLiteral("media")).toMap().isEmpty()) {
                existing.insert(iterator.key(), iterator.value());
            } else if (iterator.key() != QStringLiteral("media")) {
                existing.insert(iterator.key(), iterator.value());
            }
        }
    });
}

void BoardModel::removePost(const QString& postId)
{
    const int index = indexOfPost(postId);
    if (index < 0) {
        return;
    }
    posts_.removeAt(index);
    if (current_ == index) {
        current_ = -1;
        emit selectedChanged();
    } else if (current_ > index) {
        --current_;
        emit selectedChanged();
    }
    emit postsChanged();
    emit stateChanged();
}

void BoardModel::updatePost(const QString& postId, const std::function<void(QVariantMap&)>& updater)
{
    const int index = indexOfPost(postId);
    if (index < 0) {
        return;
    }
    QVariantMap post = posts_.at(index).toMap();
    updater(post);
    posts_[index] = post;
    emit postsChanged();
}

int BoardModel::indexOfPost(const QString& postId) const
{
    for (int index = 0; index < posts_.size(); ++index) {
        if (posts_.at(index).toMap().value(QStringLiteral("id")).toString() == postId) {
            return index;
        }
    }
    return -1;
}
