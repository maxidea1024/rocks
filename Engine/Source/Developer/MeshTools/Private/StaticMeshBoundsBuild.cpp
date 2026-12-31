#include <MeshTools/StaticMeshBoundsBuild.h>

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Text/NamePool.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>

#include "MeshAssemblyCollect.h"
#include "MeshBuildInternal.h"
#include "MeshCookCommon.h"
#include "MeshDisplacementInput.h"
#include "MeshPolyteBuild.h"
#include "StaticMeshCookAssembly.h"
#include "StaticMeshCookPolyte.h"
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

// 메시 객체에서 읽은 값이다.
struct Inputs {
    VirtualGeometrySettings settings;
    // 소스 LOD도 조립 부품도 없다. LOD 없이 쿠킹하므로 상자가 0이다.
    bool isEmpty = false;
};

Result<Inputs> ReadMesh(CookContext& context, AssetId id, ObjectHandle asset) noexcept {
    using Read = Result<Inputs>;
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
    Inputs inputs;
    inputs.settings = mesh.virtualGeometry;
    inputs.isEmpty = mesh.sourceLods.IsEmpty() && mesh.assembly.IsEmpty();
    return Read::Success(inputs);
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

    auto inputs = ReadMesh(mesh, id, asset.Value());
    if (!inputs) {
        return Bounds::Failure(inputs.Error());
    }

    if (inputs.Value().isEmpty) {
        return Bounds::Success(MeshBuildBounds{});
    }

    const VirtualGeometrySettings& settings = inputs.Value().settings;
    Array<mesh_cook::MeshDisplacementSource> displacement(allocator);
    if (settings.enabled) {
        if (auto collected =
                mesh_cook::CollectMeshDisplacement(mesh, asset.Value(), settings, displacement);
            !collected) {
            return Bounds::Failure(collected.Error());
        }
    }

    auto found = names->TryFind(mesh.profile->id.View());
    const Name profileName = found ? found.Value() : Name{};
    mesh_cook::MeshAssemblyInput assembly(allocator);
    if (auto collected =
            mesh_cook::CollectMeshAssembly(mesh, *names, profileName, asset.Value(), assembly);
        !collected) {
        return Bounds::Failure(collected.Error());
    }

    // 높이 그림의 UV 채널은 만든 라이트맵 UV일 수도 있다. 밀 때만 그것까지 만든다. 조립 메시는
    // Own이라야 바탕만 나온다(부품은 아래에서 편다).
    const auto lod = displacement.IsEmpty() && assembly.IsEmpty()
                         ? mesh_cook::ReferencedMeshLod::First
                         : mesh_cook::ReferencedMeshLod::Own;
    mesh_cook::ReferencedMeshInput input;
    if (auto resolved = mesh_cook::ResolveReferencedMesh(mesh, *names, profileName, ObjectHandle{},
                                                         asset.Value(), lod, input);
        !resolved) {
        return Bounds::Failure(resolved.Error());
    }

    StaticMeshBuildResult built(allocator);
    Array<MeshSectionInfo> sections(allocator);
    if (auto done = mesh_cook::BuildReferencedLod(mesh, *names, input, built, sections); !done) {
        return Bounds::Failure(done.Error());
    }

    MeshBuildBounds bounds = built.bounds;
    mesh_cook::MeshPolyteBuild shape(allocator);
    if (!assembly.IsEmpty()) {
        StaticMeshBuildResult expanded(allocator);
        if (auto made = mesh_cook::BuildStaticMeshAssembly(
                mesh, *names, built, settings, displacement.View(), assembly, shape, expanded);
            !made) {
            return Bounds::Failure(made.Error());
        }

        bounds = expanded.bounds;
    } else if (!displacement.IsEmpty()) {
        if (auto made =
                mesh_cook::BuildStaticMeshShape(mesh, built, settings, displacement.View(), shape);
            !made) {
            return Bounds::Failure(made.Error());
        }
    }

    // 계층을 만들지 못한 메시는 밀기 전 모양으로 쿠킹한다.
    const bool isPushed = shape.issue == mesh_cook::PolyteCookIssue::None && shape.displaced;
    return Bounds::Success(isPushed ? mesh_build::MergeBounds(bounds, shape.displacedBounds)
                                    : bounds);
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
