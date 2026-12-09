#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <PhysicsAssets/PhysicsAsset/PhysicalAnimationData.h>

namespace rocks {

// body 하나의 이름 붙은 physical animation 값이다(UE FPhysicalAnimationProfile —
// SkeletalBodySetup.h:11–22). 컴포넌트가 프로필 이름으로 body들의 값을 한꺼번에 고른다(CM14).
ROCKS_STRUCT()
struct PhysicalAnimationProfile {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() Name profileName;
    ROCKS_PROPERTY(Edit, Category = "Physical Animation") PhysicalAnimationData data;
};

} // namespace rocks
