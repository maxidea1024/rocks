#pragma once

#include <AnimationGraph/AnimationSyncMethod.h>
#include <AnimationGraph/AnimationSyncRole.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Object/AssetId.h>

namespace rocks {

// 블렌드 표본 노드의 속성이다(Docs/Design/AnimationGraph 14.8절).
ROCKS_STRUCT()
struct AnimationBlendSampleProperties {
    ROCKS_GENERATED_BODY()

    // AnimationBlend의 id다.
    ROCKS_PROPERTY(Edit, Category = "Sample", AllowedTypes = "rocks::AnimationBlend")
    AssetId blend{};
    // AnimationClipSampleProperties와 같다.
    ROCKS_PROPERTY(Edit, Category = "Sample") bool loop = true;
    ROCKS_PROPERTY(Edit, Category = "Sample", DisplayName = "Advance To Position")
    bool advance = false;
    // 동기 그룹이다(18.2절). 표본은 이끄는 역할만 받는다.
    ROCKS_PROPERTY(Edit, Category = "Sync")
    AnimationSyncMethod syncMethod = AnimationSyncMethod::None;
    // syncMethod가 Group일 때의 그룹이다.
    ROCKS_PROPERTY(Edit, Category = "Sync") Name syncGroup;
    ROCKS_PROPERTY(Edit, Category = "Sync") AnimationSyncRole syncRole = AnimationSyncRole::CanLead;
};

} // namespace rocks
