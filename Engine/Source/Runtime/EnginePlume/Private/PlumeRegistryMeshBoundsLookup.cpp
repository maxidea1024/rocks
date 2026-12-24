#include <EnginePlume/PlumeRegistryMeshBoundsLookup.h>

#include <Core/Error.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Mesh/StaticMesh/StaticMeshValidation.h>
#include <Object/ObjectRegistry.h>

namespace rocks {

namespace {

// 메시가 없다는 뜻의 열기 오류인가(경고 뒤 경계에서 뺀다). 아니면 찾기 실패로 돌려준다.
bool LookupMissing(ErrorCode error) noexcept {
    return error == ErrorCode::NotFound || error == ErrorCode::StaleHandle ||
           error == ErrorCode::Destroyed || error == ErrorCode::TypeMismatch;
}

PlumeMeshBoundsResult LookupFailure(ErrorCode error) noexcept {
    PlumeMeshBoundsResult result;
    if (!LookupMissing(error)) {
        result.status = PlumeMeshBoundsStatus::Failed;
        result.error = error;
    }

    return result;
}

} // namespace

PlumeMeshBoundsResult
PlumeRegistryMeshBoundsLookup::Find(const ObjectRef<StaticMesh>& mesh) const noexcept {
    if (mesh.Handle().IsNull()) {
        return PlumeMeshBoundsResult();
    }

    auto borrowed = registry_.Resolve<StaticMesh>(registry_.OwnerAccess(), mesh.Handle());
    if (!borrowed) {
        return LookupFailure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return LookupFailure(value.Error());
    }

    PlumeMeshBoundsResult result;
    const StaticMesh& found = *value.Value();
    if (found.renderData.lods.IsEmpty()) {
        result.status = PlumeMeshBoundsStatus::NoRenderData;
        return result;
    }

    result.status = PlumeMeshBoundsStatus::Found;
    result.box = StaticMeshExtendedBounds(found).box;
    return result;
}

} // namespace rocks
