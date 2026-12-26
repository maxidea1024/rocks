#pragma once

#include <Core/Math/Transform.h>
#include <Core/Text/Name.h>

namespace rocks {

// 편집 미리 보기에서 본 하나를 재생 중인 자세보다 더 옮기는 값이다(UE UAnimPreviewInstance의
// FAnimNode_ModifyBone — Docs/Design/EngineRuntime 38.16절).
// SkeletalMeshComponent::SetPreviewBoneOffset에 준다.
//
// 사용 예:
//   PreviewBoneOffset offset;
//   offset.bone = headName;
//   offset.offset.translation = Vec3d(0.0, 0.0, 5.0); // 머리 본의 z축으로 5cm
struct PreviewBoneOffset {
    // 메시의 본 이름이다. 메시와 같은 이름 풀(World의 NamePool)의 이름이다.
    Name bone;
    // 재생 중인 본의 좌표계에서 더할 변환이다: scale, 회전, 이동 순으로 먼저 적용하고 그다음에
    // 재생 중인 본 변환을 적용한다. 항등이면 그대로다.
    Transform offset;
};

} // namespace rocks
