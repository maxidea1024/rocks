#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 본에 애니메이션 속성이 없을 때 어디까지 찾을지다(Docs/Design/AnimationRuntime 10.5절).
ROCKS_ENUM(ScriptType)
enum class AnimationAttributeLookup : uint8 {
    // 그 본만 본다.
    BoneOnly = 0,
    // 없으면 바로 위 본까지 본다.
    ImmediateParent = 1,
    // 없으면 뿌리 본까지 거슬러 올라가며 가장 가까운 것을 쓴다.
    ParentHierarchy = 2
};

} // namespace rocks
