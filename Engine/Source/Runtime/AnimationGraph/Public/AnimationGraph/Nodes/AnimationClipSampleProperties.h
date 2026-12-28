#pragma once

#include <AnimationGraph/AnimationSyncMethod.h>
#include <AnimationGraph/AnimationSyncRole.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Object/AssetId.h>

namespace rocks {

// 클립 표본 노드의 속성이다(Docs/Design/AnimationGraph 14.8절).
ROCKS_STRUCT()
struct AnimationClipSampleProperties {
    ROCKS_GENERATED_BODY()

    // AnimationClip의 id다.
    ROCKS_PROPERTY(Edit, Category = "Sample", AllowedTypes = "rocks::AnimationClip")
    AssetId clip{};
    // 참이면 시간이 가까운 쪽으로 간 것으로 본다. advance가 거짓이면 뜻이 없다.
    ROCKS_PROPERTY(Edit, Category = "Sample") bool loop = true;
    // 참이면 지난 시간에서 준 시간까지 지나가며 이벤트와 root motion을 낸다.
    ROCKS_PROPERTY(Edit, Category = "Sample", DisplayName = "Advance To Time")
    bool advance = false;
    // 동기 그룹이다(18.2절). 표본은 이끄는 역할만 받는다.
    ROCKS_PROPERTY(Edit, Category = "Sync")
    AnimationSyncMethod syncMethod = AnimationSyncMethod::None;
    // syncMethod가 Group일 때의 그룹이다.
    ROCKS_PROPERTY(Edit, Category = "Sync") Name syncGroup;
    ROCKS_PROPERTY(Edit, Category = "Sync") AnimationSyncRole syncRole = AnimationSyncRole::CanLead;
};

} // namespace rocks
