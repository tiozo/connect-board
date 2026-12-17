#pragma once

#include <QByteArray>
#include <QString>
#include <libpq-fe.h>
#include <optional>
#include <vector>

using PgParam = std::optional<QByteArray>;

class PgResult {
public:
    PgResult() = default;
    explicit PgResult(PGresult* result);
    ~PgResult();
    PgResult(PgResult&& other) noexcept;
    PgResult& operator=(PgResult&& other) noexcept;
    PgResult(const PgResult&) = delete;
    PgResult& operator=(const PgResult&) = delete;

    bool ok() const;
    int rows() const;
    int columns() const;
    bool isNull(int row, int column) const;
    QString value(int row, int column) const;
    QString sqlState() const;
    QString errorMessage() const;

private:
    PGresult* result_ = nullptr;
};

class PgConnection {
public:
    PgConnection() = default;
    ~PgConnection();
    PgConnection(PgConnection&& other) noexcept;
    PgConnection& operator=(PgConnection&& other) noexcept;
    PgConnection(const PgConnection&) = delete;
    PgConnection& operator=(const PgConnection&) = delete;

    static PgConnection open(const QString& connectionInfo, QString* error = nullptr);
    bool isOpen() const;
    PgResult exec(const QByteArray& sql);
    PgResult execParams(const QByteArray& sql, const std::vector<PgParam>& params = {});
    bool begin(QString* error = nullptr);
    bool commit(QString* error = nullptr);
    void rollback() noexcept;

private:
    explicit PgConnection(PGconn* connection);
    PGconn* connection_ = nullptr;
};

class PgTransaction {
public:
    explicit PgTransaction(PgConnection& connection);
    ~PgTransaction();
    PgTransaction(const PgTransaction&) = delete;
    PgTransaction& operator=(const PgTransaction&) = delete;

    bool ok() const { return ok_; }
    bool commit();
    void rollback();

private:
    PgConnection& connection_;
    bool ok_ = false;
    bool finished_ = false;
};
