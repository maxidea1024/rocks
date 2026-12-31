#include <MeshTools/StaticMeshCollisionBuild.h>

#include <AssetDatabase/AssetIndex.h>
#include <AssetNugget/NuggetKey.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMeshCollisionSource.h>
#include <MeshTools/StaticMeshBuilder.h>
#include <MeshTools/StaticMeshCook.h>
#include <MeshTools/StaticMeshReduction.h>
#include <MeshTools/StaticMeshVertexOrder.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>

#include "MeshCookCommon.h"
#include "StaticMeshCookReference.h"

// 쿠킹 중 정적 메시 충돌 소스(Docs/Design/EngineRuntime 46.6절).
namespace rocks {

namespace {

namespace static_mesh_collision_build {

// 메시를 읽지 못한 실패다. related는 메시다.
Result<void> Fail(const CookContext& context, AssetId mesh, AssetDiagnosticCode code,
                  ErrorCode error, uint64 detail = 0) noexcept {
    auto failed = mesh_cook::CookFail(context, code, error, detail);
    if (context.failure != nullptr) {
        context.failure->related = mesh;
    }

    return failed;
}

// 한 번의 빌드가 메시에서 읽은 값이다.
struct Inputs {
    ObjectHandle complexMesh{};
    bool usesTriangles = false;
};

// 빌드하고 쿠킹 형식으로 패킹한 LOD 하나다.
struct PackedLod {
    explicit PackedLod(Allocator& allocator) noexcept : lod(allocator), bytes(allocator) {
    }

    StaticMeshRenderLod lod;
    Array<uint8> bytes;
    MeshBuildBounds bounds;
};

Result<void> BuildLod(CookContext& context, NamePool& names,
                      const mesh_cook::ReferencedMeshInput& input, MeshColorFormat color,
                      PackedLod& out) noexcept {
    return mesh_cook::BuildReferencedMesh(context, names, input, color, out.lod, out.bytes,
                                          out.bounds);
}

Result<void> CopyCollision(const SimpleCollision& from, SimpleCollision& to) noexcept {
    if (auto copied = to.spheres.TryAppend(from.spheres.View()); !copied) {
        return copied;
    }

    if (auto copied = to.boxes.TryAppend(from.boxes.View()); !copied) {
        return copied;
    }

    if (auto copied = to.capsules.TryAppend(from.capsules.View()); !copied) {
        return copied;
    }

    if (auto copied = to.taperedCapsules.TryAppend(from.taperedCapsules.View()); !copied) {
        return copied;
    }

    if (auto copied = to.cylinders.TryAppend(from.cylinders.View()); !copied) {
        return copied;
    }

    return to.convexes.TryAppend(from.convexes.View());
}

// 메시 객체의 값을 읽기 Borrow 안에서 옮긴다.
Result<void> ReadMesh(CookContext& context, AssetId id, ObjectHandle asset, Inputs& inputs,
                      StaticMeshCollisionBuild& out) noexcept {
    auto borrowed = context.registry->Resolve<StaticMesh>(context.access, asset);
    auto value = borrowed ? borrowed.Value().Get() : Result<StaticMesh*>::Failure(borrowed.Error());
    if (!value) {
        const bool wrongType = value.Error() == ErrorCode::TypeMismatch;
        return Fail(context, id,
                    wrongType ? AssetDiagnosticCode::TypeMismatch : AssetDiagnosticCode::None,
                    value.Error());
    }

    const StaticMesh& mesh = *value.Value();
    inputs.usesTriangles = StaticMeshUsesComplexTriangles(mesh.complexity, mesh.simpleCollision);
    inputs.complexMesh = mesh.complexCollisionMesh.Handle();
    if (auto copied = CopyCollision(mesh.simpleCollision, out.simpleCollision); !copied) {
        return Fail(context, id, AssetDiagnosticCode::None, copied.Error());
    }

    if (auto copied = CopyBodyCollisionDefaults(mesh.defaultCollision, out.defaultCollision);
        !copied) {
        return Fail(context, id, AssetDiagnosticCode::None, copied.Error());
    }

    return Result<void>::Success();
}

Result<void> LoadConvexes(CookContext& context, AssetId id, PackageBulkSource& bulk,
                          StaticMeshCollisionBuild& out) noexcept {
    Allocator& allocator = out.convexes.GetAllocator();
    for (usize index = 0; index < out.simpleCollision.convexes.Size(); ++index) {
        const CollisionConvex& convex = out.simpleCollision.convexes[index];
        ConvexGeometry geometry(allocator);
        CollisionDiagnostic failure;
        if (auto loaded = LoadConvexGeometry(convex, bulk, geometry, &failure); !loaded) {
            return Fail(context, id, AssetDiagnosticCode::InvalidSource, loaded.Error(), index);
        }

        auto points = SharedPtr<ConvexHullPoints>::TryMake(allocator, allocator);
        if (!points) {
            return Fail(context, id, AssetDiagnosticCode::None, points.Error());
        }

        // 무효 transform은 메시 자신의 쿠킹이 알린다.
        bool usesIdentity = false;
        if (auto baked = BakeConvexPoints(convex, geometry, points.Value()->points, usesIdentity);
            !baked) {
            return Fail(context, id, AssetDiagnosticCode::None, baked.Error());
        }

        if (auto pushed = out.convexes.TryPushBack(Move(points.Value())); !pushed) {
            return Fail(context, id, AssetDiagnosticCode::None, pushed.Error());
        }
    }

    return Result<void>::Success();
}

Result<void> ExtractTriangles(CookContext& context, AssetId id, const PackedLod& packed,
                              StaticMeshCollisionBuild& out) noexcept {
    if (StaticMeshCollisionTriangleCount(packed.lod) == 0) {
        return Result<void>::Success();
    }

    Allocator& allocator = out.convexes.GetAllocator();
    auto made = SharedPtr<TriangleMeshData>::TryMake(allocator, allocator);
    if (!made) {
        return Fail(context, id, AssetDiagnosticCode::None, made.Error());
    }

    TriangleMeshData& triangles = *made.Value();
    if (auto extracted =
            ExtractStaticMeshCollisionTriangles(packed.lod, packed.bytes.View(), triangles.vertices,
                                                triangles.indices, &triangles.materialSlots);
        !extracted) {
        return Fail(context, id, AssetDiagnosticCode::None, extracted.Error());
    }

    out.triangles = Move(made.Value());
    return Result<void>::Success();
}

// mesh는 메시 패키지를 가리키는 문맥이다(package와 bulkSource가 메시 것).
Result<void> Build(CookContext& mesh, AssetId id, StaticMeshCollisionBuild& out) noexcept {
    Allocator& allocator = *mesh.allocator;
    auto asset = mesh.registry->FindChild(mesh.access, mesh.package, "");
    if (!asset) {
        return Fail(mesh, id, AssetDiagnosticCode::None, asset.Error());
    }

    NamePool* names = mesh.registry->Names();
    if (names == nullptr || mesh.profile == nullptr) {
        return Fail(mesh, id, AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
    }

    auto found = names->TryFind(mesh.profile->id.View());
    const Name profileName = found ? found.Value() : Name{};
    const MeshColorFormat color = StaticMeshColorFormat(*mesh.profile);
    Inputs inputs;
    if (auto read = ReadMesh(mesh, id, asset.Value(), inputs, out); !read) {
        return read;
    }

    if (auto loaded = LoadConvexes(mesh, id, *mesh.bulkSource, out); !loaded) {
        return loaded;
    }

    // 자기 자신도 대상으로 풀려고 self에 null을 준다. 정적 메시 쿠킹과 같은 LOD(축소 LOD 포함)다.
    mesh_cook::ReferencedMeshInput baseInput;
    if (auto resolved = mesh_cook::ResolveReferencedMesh(
            mesh, *names, profileName, ObjectHandle{}, asset.Value(),
            mesh_cook::ReferencedMeshLod::First, baseInput);
        !resolved) {
        return resolved;
    }

    PackedLod base(allocator);
    if (auto built = BuildLod(mesh, *names, baseInput, color, base); !built) {
        return built;
    }

    out.box = Box<double>(base.bounds.boxMin, base.bounds.boxMax);
    out.sphereRadius = base.bounds.sphereRadius;
    if (!inputs.usesTriangles) {
        return Result<void>::Success();
    }

    // 복잡 충돌 메시가 비었거나 이 메시 자신이면 이 메시의 충돌 LOD다.
    const ObjectHandle collisionMesh =
        inputs.complexMesh.IsNull() ? asset.Value() : inputs.complexMesh;
    mesh_cook::ReferencedMeshInput collisionInput;
    if (auto resolved = mesh_cook::ResolveReferencedMesh(
            mesh, *names, profileName, ObjectHandle{}, collisionMesh,
            mesh_cook::ReferencedMeshLod::Collision, collisionInput);
        !resolved) {
        return resolved;
    }

    // 키가 같으면 같은 메시의 같은 LOD다.
    if (collisionInput.key == baseInput.key) {
        return ExtractTriangles(mesh, id, base, out);
    }

    PackedLod collision(allocator);
    auto built = BuildLod(mesh, *names, collisionInput, color, collision);
    return built ? ExtractTriangles(mesh, id, collision, out) : Move(built);
}

} // namespace static_mesh_collision_build

} // namespace

Result<void> BuildStaticMeshCollision(CookContext& context, AssetId mesh,
                                      StaticMeshCollisionBuild& out) noexcept {
    namespace build = static_mesh_collision_build;
    if (context.dependencies == nullptr) {
        return build::Fail(context, mesh, AssetDiagnosticCode::MissingDependency,
                           ErrorCode::InvalidArgument);
    }

    ObjectAccessScope scope(context.access);
    AssetDiagnostic opening;
    auto package = context.dependencies->Open(mesh, &opening);
    if (!package) {
        return build::Fail(context, mesh, AssetDiagnosticCode::MissingDependency, package.Error());
    }

    PackageBulkSource* bulk = context.dependencies->BulkSource(mesh);
    if (bulk == nullptr) {
        return build::Fail(context, mesh, AssetDiagnosticCode::MissingDependency,
                           ErrorCode::NotFound);
    }

    // 복잡 충돌 메시가 같은 패키지에 있으면 이 저장소를 쓴다.
    CookContext meshContext = context;
    meshContext.package = package.Value();
    meshContext.bulkSource = bulk;
    return build::Build(meshContext, mesh, out);
}

void WriteStaticMeshCollisionBuildKey(NuggetKeyWriter& writer) noexcept {
    writer.WriteU32(StaticMeshBuildVersion);
    writer.WriteU32(MeshMikkTSpacePatchVersion);
    writer.WriteU32(MeshBuildThresholdVersion);
    writer.WriteU32(StaticMeshReductionVersion);
    writer.WriteU32(StaticMeshVertexOrderVersion);
}

} // namespace rocks
