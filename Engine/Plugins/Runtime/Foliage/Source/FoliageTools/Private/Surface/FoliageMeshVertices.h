#pragma once

#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Core/Result.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Mesh/StaticMesh/StaticMeshLodVertices.h>
#include <Object/ObjectRegistry.h>

namespace rocks {

// AssetManager::With 안에서 메시 object의 LOD0을 열어 use(const StaticMeshLodVertices&)를 부른다.
// 오류: StaticMeshLodVertices::Open의 오류, use의 오류.
template <class Use>
Result<void> WithFoliageMeshVertices(ObjectRegistry& registry, ObjectHandle object,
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

    auto vertices = StaticMeshLodVertices::Open(*mesh.Value(), *package.Value(), 0);
    return vertices ? use(vertices.Value()) : Out::Failure(vertices.Error());
}

} // namespace rocks
