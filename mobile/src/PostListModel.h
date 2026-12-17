#pragma once

#include <QAbstractListModel>
#include <QVariantList>
#include <QVariantMap>

// Reports changes row by row so the grid keeps its scroll position when a preview
// or detail response updates a single post.
class PostListModel final : public QAbstractListModel {
    Q_OBJECT

public:
    using QAbstractListModel::QAbstractListModel;

    int rowCount(const QModelIndex& parent = {}) const override
    {
        return parent.isValid() ? 0 : static_cast<int>(items_.size());
    }

    QVariant data(const QModelIndex& index, int role) const override
    {
        if (!checkIndex(index, CheckIndexOption::IndexIsValid) || role != PostRole) {
            return {};
        }
        return items_.at(index.row());
    }

    QHash<int, QByteArray> roleNames() const override
    {
        return {{PostRole, QByteArrayLiteral("post")}};
    }

    const QVariantList& items() const { return items_; }
    int size() const { return static_cast<int>(items_.size()); }
    QVariantMap at(int row) const { return items_.value(row).toMap(); }

    void reset(const QVariantList& items)
    {
        beginResetModel();
        items_ = items;
        endResetModel();
    }

    void append(const QVariantList& items)
    {
        if (items.isEmpty()) {
            return;
        }
        beginInsertRows({}, size(), size() + static_cast<int>(items.size()) - 1);
        items_.append(items);
        endInsertRows();
    }

    void replace(int row, const QVariantMap& item)
    {
        items_[row] = item;
        emit dataChanged(index(row), index(row), {PostRole});
    }

    void remove(int row)
    {
        beginRemoveRows({}, row, row);
        items_.removeAt(row);
        endRemoveRows();
    }

private:
    static constexpr int PostRole = Qt::UserRole + 1;
    QVariantList items_;
};
