#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "StaticMeshShapes.h"

#include "../EditorMeshLog.h"
#include "CollisionWire.h"

#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Mesh/Common/MeshSocket.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Mesh/StaticMesh/StaticMeshCollisionSource.h>
#include <MeshTools/Collision/CollisionHull.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace static_mesh_shapes_file {

namespace {

Result<bool> Outcome(const Result<void>& done) noexcept {
    return done ? Result<bool>::Success(true) : Result<bool>::Failure(done.Error());
}

} // namespace

} // namespace static_mesh_shapes_file

using namespace static_mesh_shapes_file;

StaticMeshShapes::StaticMeshShapes(Allocator& allocator) noexcept
    : allocator_(allocator), sockets_(allocator), shapes_(allocator), lines_(allocator),
      hulls_(allocator) {
}

void StaticMeshShapes::Start(EditDocument& document, EditCommands& commands,
                             ObjectHandle mesh) noexcept {
    document_ = &document;
    target_.Set(MeshEditorKind::Static, document, commands, mesh);
    revision_ = 0;
}

void StaticMeshShapes::Release() noexcept {
    document_ = nullptr;
    target_.Reset();
    revision_ = 0;
    sockets_.Clear();
    shapes_.Clear();
    lines_.Clear();
    hulls_.Clear();
}

uint64 StaticMeshShapes::DocumentRevision() const noexcept {
    return document_ != nullptr ? document_->Revision() : 0;
}

void StaticMeshShapes::Refresh() noexcept {
    if (document_ == nullptr || revision_ == document_->Revision()) {
        return;
    }

    revision_ = document_->Revision();
    sockets_.Clear();
    shapes_.Clear();
    lines_.Clear();
    if (auto read = Read(); !read) {
        Log::Warning(LogEditorMesh,
                     "The viewport cannot show the sockets and collision of the mesh ({Error})",
                     ErrorCodeName(read.Error()));
        sockets_.Clear();
        shapes_.Clear();
        lines_.Clear();
    }
}

Result<void> StaticMeshShapes::Read() noexcept {
    const AssetDocument* const asset = document_->AsAssetDocument();
    if (asset == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto package = document_->History().Registry().Resolve<Package>(document_->History().Access(),
                                                                    asset->Package());
    if (!package) {
        return Result<void>::Failure(package.Error());
    }

    auto bulk = package.Value().Get();
    if (!bulk) {
        return Result<void>::Failure(bulk.Error());
    }

    const Package* const source = bulk.Value();
    const auto read = target_.Visit(
        false, MeshVisitor::CreateLambda([this, source](const MeshView& view) noexcept {
            const StaticMesh& mesh = *view.staticMesh;
            minimumLod_ = mesh.minLod.defaultValue;
            simpleAsComplex_ =
                !StaticMeshUsesComplexTriangles(mesh.complexity, mesh.simpleCollision);
            Result<void> copied = sockets_.TryReserve(mesh.sockets.Size());
            for (const MeshSocket& socket : mesh.sockets) {
                if (copied) {
                    copied = sockets_.TryPushBack(
                        {.name = socket.name,
                         .pose = Transform(socket.relativeRotation.ToQuaternion(),
                                           socket.relativeLocation, socket.relativeScale)});
                }
            }

            return Outcome(copied ? AppendShapes(mesh, *source) : Move(copied));
        }));
    return read ? Result<void>::Success() : Result<void>::Failure(read.Error());
}

Result<void> StaticMeshShapes::AppendShapes(const StaticMesh& mesh,
                                            const Package& package) noexcept {
    const SimpleCollision& collision = mesh.simpleCollision;
    Array<Hull> previous = Move(hulls_);
    hulls_ = Array<Hull>(allocator_);
    for (const CollisionConvex& convex : collision.convexes) {
        if (auto taken = TakeHull(convex, package, previous); !taken) {
            return taken;
        }
    }

    struct Kind {
        SimpleCollisionShapeKind kind = SimpleCollisionShapeKind::None;
        usize count = 0;
    };

    const Kind kinds[] = {
        {SimpleCollisionShapeKind::Sphere, collision.spheres.Size()},
        {SimpleCollisionShapeKind::Box, collision.boxes.Size()},
        {SimpleCollisionShapeKind::Capsule, collision.capsules.Size()},
        {SimpleCollisionShapeKind::TaperedCapsule, collision.taperedCapsules.Size()},
        {SimpleCollisionShapeKind::Cylinder, collision.cylinders.Size()},
        {SimpleCollisionShapeKind::Convex, collision.convexes.Size()}};
    for (const Kind& kind : kinds) {
        for (usize index = 0; index < kind.count; ++index) {
            Shape shape;
            shape.ref = {.kind = kind.kind, .index = static_cast<uint32>(index)};
            // 방금 센 번호라 늘 있다.
            shape.pose = CollisionShapeTransform(collision, shape.ref).ValueOr(Transform());
            shape.firstLine = lines_.Size();
            const ConvexGeometry* const hull =
                kind.kind == SimpleCollisionShapeKind::Convex ? &hulls_[index].geometry : nullptr;
            if (auto added = AppendCollisionShapeWire(collision, shape.ref, hull, lines_); !added) {
                return added;
            }

            shape.lineCount = lines_.Size() - shape.firstLine;
            shape.bounds =
                CollisionShapeBounds(collision, shape.ref,
                                     hull != nullptr ? hull->vertices.View() : Span<const Vec3d>());
            if (auto added = shapes_.TryPushBack(shape); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> StaticMeshShapes::TakeHull(const CollisionConvex& convex, const Package& package,
                                        Array<Hull>& previous) noexcept {
    Hull hull(allocator_);
    hull.convex = convex;
    for (Hull& known : previous) {
        if ((known.failed || !known.geometry.vertices.IsEmpty()) &&
            known.convex.vertices == convex.vertices && known.convex.indices == convex.indices) {
            hull.geometry = Move(known.geometry);
            hull.failed = known.failed;
            return hulls_.TryPushBack(Move(hull));
        }
    }

    // 같은 bulk를 쓰는 복제본이 이미 있으면 그 점을 베낀다.
    for (const Hull& known : hulls_) {
        if (known.convex.vertices == convex.vertices && known.convex.indices == convex.indices) {
            hull.failed = known.failed;
            Result<void> copied = hull.geometry.vertices.TryAppend(known.geometry.vertices.View());
            if (copied) {
                copied = hull.geometry.indices.TryAppend(known.geometry.indices.View());
            }

            return copied ? hulls_.TryPushBack(Move(hull)) : Move(copied);
        }
    }

    // 읽지 못한 convex 하나 때문에 나머지를 감추지 않는다. 그 형상만 그리지 않는다.
    Result<void> loaded = LoadConvexGeometry(convex, package, hull.geometry);
    if (loaded) {
        const Result<bool> completed = CompleteCollisionHull(hull.geometry);
        if (!completed) {
            loaded = Result<void>::Failure(completed.Error());
        }
    }

    if (!loaded) {
        if (loaded.Error() == ErrorCode::OutOfMemory) {
            return loaded;
        }

        Log::Warning(LogEditorMesh, "The viewport cannot show convex collision {Index} ({Error})",
                     hulls_.Size(), ErrorCodeName(loaded.Error()));
        hull.geometry.vertices.Clear();
        hull.geometry.indices.Clear();
        hull.failed = true;
    }

    return hulls_.TryPushBack(Move(hull));
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
