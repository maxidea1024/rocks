#include <MeshTools/StaticMeshBoundsBuild.h>

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Text/NamePool.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>

#include "StaticMeshCookReference.h"

// 쿠킹하지 않고 구하는 정적 메시의 상자(Docs/Design/Terrain 8.13.6절).
namespace rocks {

namespace {

namespace static_mesh_bounds_build {

using Bounds = Result<MeshBuildBounds>;

// 메시를 읽지 못한 실패다. related는 메시다.
Bounds Fail(const CookContext& context, AssetId mesh, AssetDiagnosticCode code,
            ErrorCode error) noexcept {
    (void)mesh_cook::ReferencedAssetFail(context, mesh, code, error);
    return Bounds::Failure(error);
}

// 소스 LOD도 조립 부품도 없는지다. 그런 메시는 LOD 없이 쿠킹하므로 상자가 0이다.
Result<bool> IsEmptyMesh(CookContext& context, AssetId id, ObjectHandle asset) noexcept {
    using Read = Result<bool>;
    auto borrowed = context.registry->Resolve<StaticMesh>(context.access, asset);
    auto value = borrowed ? borrowed.Value().Get() : Result<StaticMesh*>::Failure(borrowed.Error());
    if (!value) {
        const bool wrongType = value.Error() == ErrorCode::TypeMismatch;
        (void)mesh_cook::ReferencedAssetFail(
            context, id, wrongType ? AssetDiagnosticCode::TypeMismatch : AssetDiagnosticCode::None,
            value.Error());
        return Read::Failure(value.Error());
    }

    const StaticMesh& mesh = *value.Value();
    return Read::Success(mesh.sourceLods.IsEmpty() && mesh.assembly.IsEmpty());
}

// mesh는 메시 패키지를 가리키는 문맥이다(package와 bulkSource가 메시 것).
Bounds Build(CookContext& mesh, AssetId id) noexcept {
    Allocator& allocator = *mesh.allocator;
    NamePool* names = mesh.registry->Names();
    if (names == nullptr || mesh.profile == nullptr) {
        return Fail(mesh, id, AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
    }

    auto asset = mesh.registry->FindChild(mesh.access, mesh.package, "");
    if (!asset) {
        return Fail(mesh, id, AssetDiagnosticCode::None, asset.Error());
    }

    auto empty = IsEmptyMesh(mesh, id, asset.Value());
    if (!empty) {
        return Bounds::Failure(empty.Error());
    }

    if (empty.Value()) {
        return Bounds::Success(MeshBuildBounds{});
    }

    auto found = names->TryFind(mesh.profile->id.View());
    const Name profileName = found ? found.Value() : Name{};
    mesh_cook::ReferencedMeshInput input;
    if (auto resolved = mesh_cook::ResolveReferencedMesh(
            mesh, *names, profileName, ObjectHandle{}, asset.Value(),
            mesh_cook::ReferencedMeshLod::Bounds, input);
        !resolved) {
        return Bounds::Failure(resolved.Error());
    }

    StaticMeshBuildResult built(allocator);
    Array<MeshSectionInfo> sections(allocator);
    if (auto done = mesh_cook::BuildReferencedLod(mesh, *names, input, built, sections); !done) {
        return Bounds::Failure(done.Error());
    }

    return Bounds::Success(built.bounds);
}

} // namespace static_mesh_bounds_build

} // namespace

Result<MeshBuildBounds> BuildStaticMeshBounds(CookContext& context, AssetId mesh) noexcept {
    namespace build = static_mesh_bounds_build;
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

    CookContext meshContext = context;
    meshContext.package = package.Value();
    meshContext.bulkSource = bulk;
    auto built = build::Build(meshContext, mesh);
    if (!built && context.failure != nullptr && context.failure->related.IsNull()) {
        // 메시 자신의 설정이나 빌드가 틀렸다. context.entry는 부른 쪽의 에셋이라 메시를 따로
        // 알린다.
        context.failure->related = mesh;
    }

    return built;
}

} // namespace rocks
