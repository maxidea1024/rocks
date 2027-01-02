#pragma once

#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Core/Result.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Mesh/StaticMesh/StaticMeshLodVertices.h>
#include <Object/ObjectRegistry.h>

namespace rocks {

// 정적 메시 object의 LOD lod를 열어 use를 부른다. use는 `Result<void>(const StaticMeshLodVertices&)
// noexcept`이고, 받은 창은 그 안에서만 쓴다. 메시의 lease를 쥐었거나 AssetManager::With 안일 때
// registry의 소유 스레드에서 부른다. 오류: object가 정적 메시가 아니면 TypeMismatch,
// StaticMeshLodVertices::Open의 오류, use의 오류.
//
// 사용 예(정점의 수를 센다):
//   auto read = WithStaticMeshLodVertices(
//       manager.Registry(), lease.Object(), 0,
//       [&count](const StaticMeshLodVertices& lod) noexcept {
//           count = lod.VertexCount();
//           return Result<void>::Success();
//       });
template <class Use>
Result<void> WithStaticMeshLodVertices(ObjectRegistry& registry, ObjectHandle object, uint32 lod,
                                       Use use) noexcept {
    using Out = Result<void>;
    const ObjectAccessContext access = registry.OwnerAccess();
    auto meshRef = registry.Resolve<StaticMesh>(access, object);
    if (!meshRef) {
        return Out::Failure(meshRef.Error());
    }

    auto outermost = registry.GetOutermost(access, object);
    if (!outermost) {
        return Out::Failure(outermost.Error());
    }

    auto packageRef = registry.Resolve<Package>(access, outermost.Value());
    if (!packageRef) {
        return Out::Failure(packageRef.Error());
    }

    auto mesh = meshRef.Value().Get();
    auto package = packageRef.Value().Get();
    if (!mesh || !package) {
        return Out::Failure(mesh ? package.Error() : mesh.Error());
    }

    auto vertices = StaticMeshLodVertices::Open(*mesh.Value(), *package.Value(), lod);
    return vertices ? use(vertices.Value()) : Out::Failure(vertices.Error());
}

} // namespace rocks
