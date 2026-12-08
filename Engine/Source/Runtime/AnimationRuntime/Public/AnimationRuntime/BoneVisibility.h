#pragma once

#include <Base/Types.h>

namespace rocks {

// 본 보이기 상태다(Docs/Design/AnimationRuntime 9.2절, UE EBoneVisibilityStatus). Visible이 아니면
// skinning 행렬이 부모 위치로 접힌다(크기 0).
enum class BoneVisibility : uint8 {
    HiddenByParent = 0,
    Visible = 1,
    ExplicitlyHidden = 2
};

} // namespace rocks
