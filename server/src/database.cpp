#include "database.h"

#include <utility>

PgResult::PgResult(PGresult* result)
    : result_(result) {}

PgResult::~PgResult() {
    if (result_) {
        PQclear(result_);
    }
}

PgResult::PgResult(PgResult&& other) noexcept
    : result_(std::exchange(other.result_, nullptr)) {}

PgResult& PgResult::operator=(PgResult&& other) noexcept {
    if (this != &other) {
        if (result_) {
            PQclear(result_);
        }
        result_ = std::exchange(other.result_, nullptr);
    }
    return *this;
}

bool PgResult::ok() const {
    if (!result_) {
        return false;
    }
    const ExecStatusType status = PQresultStatus(result_);
    return status == PGRES_COMMAND_OK || status == PGRES_TUPLES_OK;
}

int PgResult::rows() const {
    return result_ ? PQntuples(result_) : 0;
}

int PgResult::columns() const {
    return result_ ? PQnfields(result_) : 0;
}

bool PgResult::isNull(int row, int column) const {
    return !result_ || PQgetisnull(result_, row, column) == 1;
}

QString PgResult::value(int row, int column) const {
    if (!result_ || PQgetisnull(result_, row, column) == 1) {
        return {};
    }
    return QString::fromUtf8(PQgetvalue(result_, row, column));
}

QString PgResult::sqlState() const {
    if (!result_) {
        return {};
    }
    const char* state = PQresultErrorField(result_, PG_DIAG_SQLSTATE);
    return state ? QString::fromUtf8(state) : QString();
}

QString PgResult::errorMessage() const {
    return result_ ? QString::fromUtf8(PQresultErrorMessage(result_)) : QString();
}

PgConnection::PgConnection(PGconn* connection)
    : connection_(connection) {}

PgConnection::~PgConnection() {
    if (connection_) {
        PQfinish(connection_);
    }
}

PgConnection::PgConnection(PgConnection&& other) noexcept
    : connection_(std::exchange(other.connection_, nullptr)) {}

PgConnection& PgConnection::operator=(PgConnection&& other) noexcept {
    if (this != &other) {
        if (connection_) {
            PQfinish(connection_);
        }
        connection_ = std::exchange(other.connection_, nullptr);
    }
    return *this;
}

PgConnection PgConnection::open(const QString& connectionInfo, QString* error) {
    PGconn* connection = PQconnectdb(connectionInfo.toUtf8().constData());
    if (!connection) {
        if (error) {
            *error = QStringLiteral("Failed to allocate database connection.");
        }
        return {};
    }
    if (PQstatus(connection) != CONNECTION_OK) {
        if (error) {
            *error = QString::fromUtf8(PQerrorMessage(connection));
        }
        PQfinish(connection);
        return {};
    }
    if (PQsetClientEncoding(connection, "UTF8") != 0) {
        if (error) {
            *error = QString::fromUtf8(PQerrorMessage(connection));
        }
        PQfinish(connection);
        return {};
    }
    return PgConnection(connection);
}

bool PgConnection::isOpen() const {
    return connection_ && PQstatus(connection_) == CONNECTION_OK;
}

PgResult PgConnection::exec(const QByteArray& sql) {
    if (!isOpen()) {
        return {};
    }
    return PgResult(PQexec(connection_, sql.constData()));
}

PgResult PgConnection::execParams(const QByteArray& sql, const std::vector<PgParam>& params) {
    if (!isOpen()) {
        return {};
    }
    std::vector<const char*> values;
    std::vector<int> lengths;
    values.reserve(params.size());
    lengths.reserve(params.size());
    for (const PgParam& param : params) {
        if (!param.has_value()) {
            values.push_back(nullptr);
            lengths.push_back(0);
        } else {
            values.push_back(param->constData());
            lengths.push_back(static_cast<int>(param->size()));
        }
    }
    return PgResult(PQexecParams(
        connection_,
        sql.constData(),
        static_cast<int>(params.size()),
        nullptr,
        values.empty() ? nullptr : values.data(),
        lengths.empty() ? nullptr : lengths.data(),
        nullptr,
        0));
}

bool PgConnection::begin(QString* error) {
    PgResult result = exec(QByteArrayLiteral("BEGIN"));
    if (!result.ok()) {
        if (error) {
            *error = result.errorMessage();
        }
        return false;
    }
    return true;
}

bool PgConnection::commit(QString* error) {
    PgResult result = exec(QByteArrayLiteral("COMMIT"));
    if (!result.ok()) {
        if (error) {
            *error = result.errorMessage();
        }
        return false;
    }
    return true;
}

void PgConnection::rollback() noexcept {
    if (!isOpen()) {
        return;
    }
    PGresult* result = PQexec(connection_, "ROLLBACK");
    if (result) {
        PQclear(result);
    }
}

PgTransaction::PgTransaction(PgConnection& connection)
    : connection_(connection) {
    ok_ = connection_.begin();
}

PgTransaction::~PgTransaction() {
    if (!finished_) {
        connection_.rollback();
    }
}

bool PgTransaction::commit() {
    if (finished_ || !ok_) {
        finished_ = true;
        return false;
    }
    const bool committed = connection_.commit();
    finished_ = true;
    ok_ = ok_ && committed;
    return committed;
}

void PgTransaction::rollback() {
    if (finished_) {
        return;
    }
    connection_.rollback();
    finished_ = true;
    ok_ = false;
}
