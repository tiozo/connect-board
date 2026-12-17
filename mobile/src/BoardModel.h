#pragma once

#include "ApiClient.h"

#include <QObject>
#include <QVariant>
#include <QVariantList>
#include <QVariantMap>

#include <functional>

class BoardModel final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList posts READ posts NOTIFY postsChanged)
    Q_PROPERTY(int selected READ selected WRITE setSelected NOTIFY selectedChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY stateChanged)
    Q_PROPERTY(bool hasMore READ hasMore NOTIFY stateChanged)
    Q_PROPERTY(QString errorMessage READ errorMessage NOTIFY errorMessageChanged)
    Q_PROPERTY(bool signedIn READ signedIn NOTIFY signedInChanged)
    Q_PROPERTY(QObject* api READ api CONSTANT)
    Q_PROPERTY(bool canGoPrevious READ canGoPrevious NOTIFY selectedChanged)
    Q_PROPERTY(bool canGoNext READ canGoNext NOTIFY selectedChanged)

public:
    explicit BoardModel(ApiClient* api, QObject* parent = nullptr);

    QVariantList posts() const { return posts_; }
    int selected() const { return current_; }
    void setSelected(int index);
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
    Q_INVOKABLE void signOut();

signals:
    void postsChanged();
    void selectedChanged();
    void stateChanged();
    void errorMessageChanged();
    void signedInChanged();

private:
    void setSamplePosts();
    void clearPosts();
    void handleReceivedPage(const QVariantList& items, const QString& nextCursor);
    void handlePreviewReady(const QString& postId, const QString& dataUrl);
    void handleMediaReady(const QString& postId, const QString& contentType, const QString& dataUrl);
    void handlePostDetail(const QString& postId, const QVariantMap& post);
    void removePost(const QString& postId);
    void updatePost(const QString& postId, const std::function<void(QVariantMap&)>& updater);
    int indexOfPost(const QString& postId) const;

    ApiClient* api_ = nullptr;
    QVariantList posts_;
    int current_ = -1;
    bool loading_ = false;
    QString nextCursor_;
    QString error_;
    bool pendingNextAfterLoad_ = false;
    bool hadSignedIn_ = false;
};
