#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 본별 블렌드 프로필에서 본 하나의 값이다(UE FBlendProfileBoneEntry —
// Docs/Design/AnimationComposition 7.3절). 자식 본에는 적용하지 않는다.
ROCKS_STRUCT()
struct BoneBlendScale {
    ROCKS_GENERATED_BODY()

    // 가상 본이어도 된다. 스켈레톤이나 메시에 없는 본은 쓸 때 건너뛴다.
    ROCKS_PROPERTY(Edit, Category = "Blend Profile", DisplayName = "Bone") Name boneName;
    // 유한하고 0 이상이다. 뜻은 프로필의 mode가 정한다.
    ROCKS_PROPERTY(Edit, Category = "Blend Profile", Min = 0, DisplayName = "Blend Scale")
    float scale = 1.0f;
};

} // namespace rocks
