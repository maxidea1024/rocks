#pragma once

#include <AnimationGraph/AnimationSyncMethod.h>
#include <AnimationGraph/AnimationSyncRole.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Object/AssetId.h>

namespace rocks {

// 블렌드 재생 노드의 속성이다(Docs/Design/AnimationGraph 13.5절).
ROCKS_STRUCT()
struct AnimationBlendNodeProperties {
    ROCKS_GENERATED_BODY()

    // AnimationBlend의 id다.
    ROCKS_PROPERTY(Edit, Category = "Playback", AllowedTypes = "rocks::AnimationBlend")
    AssetId blend{};
    // 거짓이면 끝에서 멈춘다.
    ROCKS_PROPERTY(Edit, Category = "Playback") bool loop = true;
    // 쓰이지 않다가 다시 쓰이면 처음부터 재생한다.
    ROCKS_PROPERTY(Edit, Category = "Playback", DisplayName = "Reset When Relevant")
    bool resetOnRelevant = false;
    // 켜면 상태 기계의 자동 전이와 남은 시간이 이 재생을 세지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Playback", DisplayName = "Ignore for Automatic Transitions")
    bool ignoreForAutomatic = false;
    // 동기 그룹이다(18.2절).
    ROCKS_PROPERTY(Edit, Category = "Sync")
    AnimationSyncMethod syncMethod = AnimationSyncMethod::None;
    // syncMethod가 Group일 때의 그룹이다.
    ROCKS_PROPERTY(Edit, Category = "Sync") Name syncGroup;
    ROCKS_PROPERTY(Edit, Category = "Sync") AnimationSyncRole syncRole = AnimationSyncRole::CanLead;
    // 새로 들어오며 이끌 때 그룹의 지점으로 옮기지 않고 자기 위치에서 시작한다.
    ROCKS_PROPERTY(Edit, Category = "Sync", DisplayName = "Start At Own Position")
    bool startAtOwnPosition = false;
};

} // namespace rocks
