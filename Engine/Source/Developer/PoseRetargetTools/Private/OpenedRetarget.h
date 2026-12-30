#pragma once

#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {
struct AssetDiagnostic;
class EditorPackageSet;
} // namespace rocks

namespace rocks::clip_retarget {

// 클립마다 바뀌지 않는 에셋들이다. 모두 열려 있다.
struct OpenedRetarget {
    // 셋을 열고 두 메시의 뼈대를 찾는다. 오류(Error 로그, failure 진단): 여는 오류, 타입이 다름
    // TypeMismatch, 메시에 뼈대가 없음 InvalidArgument.
    Result<void> Open(EditorPackageSet& set, AssetId retargetId, AssetId sourceMeshId,
                      AssetId targetMeshId, AssetDiagnostic* failure) noexcept;

    ObjectHandle retarget;
    ObjectHandle sourceMesh;
    ObjectHandle targetMesh;
    ObjectHandle sourceSkeleton;
    ObjectHandle targetSkeleton;
    AssetId sourceSkeletonId;
    AssetId targetSkeletonId;
};

} // namespace rocks::clip_retarget
