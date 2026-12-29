#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <MeshTools/SkeletalMeshImportBoneFilter.h>

// 스킨 메시 임포트 명세의 표본 영역 하나다(Docs/Design/MeshAnimationAssets 6.7.3절 5 —
// SkeletalMeshSamplingRegion, UE FSkeletalMeshSamplingRegion). 기본값은 SkeletalMeshSamplingRegion
// 기본값과 같다. 빈 이름은 None이다.
namespace rocks {

struct SkeletalMeshImportRegion {
    StringView name{};
    // 원본 LOD 번호다(−1 = 마지막 LOD). 범위 밖도 받는다(쿠킹이 경고한다).
    int32 lodIndex = -1;
    bool supportUniformlyDistributedSampling = false;
    // 머티리얼 슬롯 이름이다.
    Span<const StringView> materialFilters{};
    Span<const SkeletalMeshImportBoneFilter> boneFilters{};
};

} // namespace rocks
