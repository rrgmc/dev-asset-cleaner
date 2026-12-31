#pragma once

#include "AppCleaner.h"
#include "DockerEngine.h"

#include <functional>

// What Docker Desktop stores: images, containers and the build cache. All of it is inside one disk
// image, so the findings are not files (Finding::isFile), and the engine sizes and deletes them.
// That is for good, so each is the user's choice at most. Docker has to run.
//
// - Build cache: what builds left to go faster. The engine keeps the part that is in use.
// - Images that no container uses, also a stopped one. Only the space that no other image shares
//   counts.
// - Containers that stopped long ago. The files written in one go with it.
//
// Volumes hold databases and the like. They are shown, but never deleted.
//
// The folder is ~/.docker, which has the engine's socket, and not the one with the disk image:
// macOS protects ~/Library/Containers from other apps, and the user can move the image.
class DockerCleaner : public AppCleaner
{
public:
    // A container that stopped within this many days is in use.
    static constexpr int RecentDays = 30;

    using Engine = std::function<DockerEngine::Reply(const QByteArray &method,
                                                     const QByteArray &target,
                                                     const CancelCheck &canceled)>;

    // Tests replace the engine. Without one, it is Docker Desktop's.
    explicit DockerCleaner(Engine engine = {});

    QString id() const override;
    QString name() const override;
    QString description() const override;
    QList<Part> parts() const override;
    QString root(System system) const override;
    bool hasData(const QString &root) const override;
    QList<Finding> find(const QString &root, const QStringList &parts,
                        const CancelCheck &canceled) const override;
    bool removeByTool(const QString &toolId, QString *error) const override;

private:
    DockerEngine::Reply removeImage(const QString &id) const;
    DockerEngine::Reply removeContainer(const QString &id) const;

    Engine m_engine;
};
