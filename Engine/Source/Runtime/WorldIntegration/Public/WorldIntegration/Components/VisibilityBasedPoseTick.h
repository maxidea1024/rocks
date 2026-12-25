#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 화면에 보이지 않을 때 pose Tick·본 갱신을 어떻게 할지다(UE EVisibilityBasedAnimTickOption — 값
// 순서 그대로, Docs/Design/EngineRuntime 38.3절). 값마다 하는 일은
// Docs/Design/AnimationComposition 8.4절이다.
ROCKS_ENUM()
enum class VisibilityBasedPoseTick : uint8 {
    // 보이든 아니든 Tick하고 본 변환을 갱신한다.
    AlwaysTickPoseAndRefreshBones = 0,
    // 늘 Tick하고, 본 변환은 보일 때만 갱신한다.
    AlwaysTickPose = 1,
    // 보이면 Tick·본 갱신, 안 보이면 애니메이션 컴포지션을 재생할 때만 Tick하고 본을 갱신한다.
    OnlyTickAnimationCompositionsAndRefreshBonesWhenPlaying = 2,
    // 보이면 Tick·본 갱신, 안 보이면 애니메이션 컴포지션의 시간만 진행한다.
    OnlyTickAnimationCompositionsWhenNotRendered = 3,
    // 보일 때만 Tick하고 본을 갱신한다.
    OnlyTickPoseWhenRendered = 4,
};

} // namespace rocks
