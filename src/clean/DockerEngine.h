#pragma once

#include "Scanner.h"

#include <QByteArray>
#include <QString>

// Docker Desktop's engine on this computer, through its HTTP API. Docker keeps everything in one
// disk image, so only the engine can tell what is in it and delete a part of it.
namespace DockerEngine {

struct Reply
{
    int status = 0;    // the HTTP status, or 0 without an answer
    QByteArray body;
    QString error;     // why there is no answer, or why the engine refused, for the user

    bool ok() const { return status >= 200 && status < 300; }
};

// The socket of Docker Desktop below its folder, ~/.docker.
QString socketPath(const QString &root);

// Sends a request, such as "GET" and "/system/df", to the engine that listens on `socket`, and
// waits for the answer. The target has no API version, and is percent-encoded. Never starts
// Docker, and never reads DOCKER_HOST or a Docker context, which can name another computer. Call
// it on a worker thread.
Reply request(const QString &socket, const QByteArray &method, const QByteArray &target,
              const CancelCheck &canceled = {});

} // namespace DockerEngine
