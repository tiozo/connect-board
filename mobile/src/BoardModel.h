#pragma once

#include "ApiClient.h"
#include "PostListModel.h"

#include <QObject>
#include <QTimer>
#include <QVariant>
#include <QVariantList>
#include <QVariantMap>

#include <functional>

// One feed of posts: either the ones the account received or the ones it sent.
class BoardModel final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList posts READ posts NOTIFY postsChanged)
    Q_PROPERTY(QAbstractItemModel* grid READ grid CONSTANT)
    Q_PROPERTY(bool sentFeed READ sentFeed CONSTANT)
    Q_PROPERTY(int count READ count NOTIFY postsChanged)
    Q_PROPERTY(int selected READ selected WRITE setSelected NOTIFY selectedChanged)
    Q_PROPERTY(QVariantMap current READ current NOTIFY currentChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY stateChanged)
    Q_PROPERTY(bool hasMore READ hasMore NOTIFY stateChanged)
    Q_PROPERTY(QString errorMessage READ errorMessage NOTIFY errorMessageChanged)
    Q_PROPERTY(bool signedIn READ signedIn NOTIFY signedInChanged)
    Q_PROPERTY(QObject* api READ api CONSTANT)
    Q_PROPERTY(bool canGoPrevious READ canGoPrevious NOTIFY navigationChanged)
    Q_PROPERTY(bool canGoNext READ canGoNext NOTIFY navigationChanged)

public:
    enum class Feed { Received, Sent };

    explicit BoardModel(ApiClient* api, Feed feed = Feed::Received, QObject* parent = nullptr);

    QVariantList posts() const { return posts_.items(); }
    QAbstractItemModel* grid() { return &posts_; }
    bool sentFeed() const { return feed_ == Feed::Sent; }
    int count() const { return posts_.size(); }
    int selected() const { return current_; }
    void setSelected(int index);
    QVariantMap current() const { return current_ >= 0 ? posts_.at(current_) : QVariantMap(); }
    bool loading() const { return loading_; }
    bool hasMore() const { return !nextCursor_.isEmpty(); }
    QString errorMessage() const { return error_; }
    bool signedIn() const { return api_ && api_->signedIn(); }
    QObject* api() const { return api_; }
    bool canGoPrevious() const { return current_ > 0; }
    bool canGoNext() const { return current_ >= 0 && (current_ + 1 < posts_.size() || hasMore()); }

    Q_INVOKABLE void loadMore();
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void nextPost();
    Q_INVOKABLE void previousPost();
    Q_INVOKABLE void hideSelected();
    Q_INVOKABLE void retractSelected();

signals:
    void postsChanged();
    void selectedChanged();
    void currentChanged();
    void stateChanged();
    void navigationChanged();
    void errorMessageChanged();
    void signedInChanged();

private:
    void setSamplePosts();
    void handleAccountChanged();
    void handlePage(const QVariantList& items, const QString& nextCursor);
    void handlePreviewReady(const QString& postId, const QString& dataUrl);
    void handleMediaReady(const QString& postId, const QString& contentType, const QString& dataUrl);
    void handlePostDetail(const QString& postId, const QVariantMap& post);
    void removePost(const QString& postId);
    void removeExpired();
    void updatePost(const QString& postId, const std::function<void(QVariantMap&)>& updater);
    void requestPage(const QString& cursor);
    void finishLoading();
    void setCurrent(int index);
    void setError(const QString& message);
    bool sameFirstPage(const QVariantList& items) const;
    int indexOfPost(const QString& postId) const;

    ApiClient* api_ = nullptr;
    const Feed feed_;
    PostListModel posts_;
    QTimer expiryTimer_;
    int current_ = -1;
    bool loading_ = false;
    bool replacing_ = false;
    bool refreshQueued_ = false;
    QString nextCursor_;
    QString error_;
    bool pendingNextAfterLoad_ = false;
    bool hadSignedIn_ = false;
};
