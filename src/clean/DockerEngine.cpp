#include "DockerEngine.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>

namespace {

// The oldest version that every supported engine still answers. Later ones change the fields of
// /system/df, so the version is fixed.
constexpr char ApiVersion[] = "/v1.44";

constexpr int ConnectMs = 5000;
constexpr int AnswerMs = 5 * 60 * 1000;  // measuring many images, or deleting a large cache
constexpr int StepMs = 200;              // how often to look for a cancel

QString tr(const char *text)
{
    return QCoreApplication::translate("DockerEngine", text);
}

} // namespace

namespace DockerEngine {

QString socketPath(const QString &root)
{
    return root + QStringLiteral("/run/docker.sock");
}

Reply request(const QString &socket, const QByteArray &method, const QByteArray &target,
              const CancelCheck &canceled)
{
    Reply reply;
    QLocalSocket connection;
    connection.connectToServer(socket);
    if (!connection.waitForConnected(ConnectMs)) {
        // The socket's file stays after Docker quits.
        reply.error = tr("Docker is not running. Start Docker Desktop and scan again.");
        return reply;
    }
    // HTTP 1.0, so that the answer ends with the connection and never comes in chunks.
    connection.write(method + ' ' + ApiVersion + target
                     + " HTTP/1.0\r\nHost: docker\r\nContent-Length: 0\r\n\r\n");
    QByteArray answer;
    QElapsedTimer timer;
    timer.start();
    while (connection.state() != QLocalSocket::UnconnectedState) {
        if (canceled && canceled()) {
            reply.error = tr("Canceled.");
            return reply;
        }
        if (timer.hasExpired(AnswerMs)) {
            reply.error = tr("Docker did not answer in time.");
            return reply;
        }
        connection.waitForReadyRead(StepMs);
        answer += connection.readAll();
    }
    answer += connection.readAll();

    const qsizetype end = answer.indexOf("\r\n\r\n");
    const QByteArray statusLine = answer.left(answer.indexOf("\r\n"));
    const int status = statusLine.split(' ').value(1).toInt();
    if (end < 0 || !statusLine.startsWith("HTTP/1.") || status < 100) {
        reply.error = tr("Docker closed the connection without an answer.");
        return reply;
    }
    reply.status = status;
    reply.body = answer.mid(end + 4);
    if (!reply.ok()) {
        reply.error = QJsonDocument::fromJson(reply.body)
                          .object()
                          .value(QLatin1String("message"))
                          .toString();
        if (reply.error.isEmpty())
            reply.error = tr("Docker answered with the error %1.").arg(status);
    }
    return reply;
}

} // namespace DockerEngine
