#pragma once

#include <Core/Text/StringView.h>

// 스킨 메시 임포트 명세의 표본 영역 뼈 필터 하나다(Docs/Design/MeshAnimationAssets 6.7.3절 5 —
// SkeletalMeshSamplingBoneFilter, UE FSkeletalMeshSamplingRegionBoneFilter). 뼈 이름은 메시에
// 없어도 된다(쿠킹이 경고한다 — Plume 9.21.7절).
namespace rocks {

struct SkeletalMeshImportBoneFilter {
    // 빈 이름은 None이다.
    StringView boneName{};
    bool includeOrExclude = true;
    bool applyToChildren = true;
};

} // namespace rocks
