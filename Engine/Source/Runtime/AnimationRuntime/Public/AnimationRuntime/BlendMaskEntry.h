#pragma once

#include <Core/Text/Name.h>

namespace rocks {

// 섞기 마스크 항목 하나다(Docs/Design/AnimationRuntime 7.9.1절, UE BlendMask 방식
// FBlendProfileBoneEntry). boneName 본의 가중을 scale로 덮는다(clamp하지 않는다).
struct BlendMaskEntry {
    Name boneName;
    float scale = 0.0f;
};

} // namespace rocks
