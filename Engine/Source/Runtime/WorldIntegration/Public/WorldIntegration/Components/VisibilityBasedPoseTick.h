#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 화면에 보이지 않을 때 pose Tick·본 갱신을 어떻게 할지다(UE EVisibilityBasedAnimTickOption — 값
// 순서 그대로, Docs/Design/EngineRuntime 38.3절). 적용은 CM7e다.
ROCKS_ENUM()
enum class VisibilityBasedPoseTick : uint8 {
    // 보이든 아니든 Tick하고 본 변환을 갱신한다.
    AlwaysTickPoseAndRefreshBones = 0,
    // 늘 Tick하고, 본 변환은 보일 때만 갱신한다.
    AlwaysTickPose = 1,
    // 보이면 Tick·본 갱신, 안 보이면 montage를 재생할 때만 montage와 본 갱신.
    OnlyTickMontagesAndRefreshBonesWhenPlayingMontages = 2,
    // 보이면 Tick·본 갱신, 안 보이면 montage만 갱신.
    OnlyTickMontagesWhenNotRendered = 3,
    // 보일 때만 Tick하고 본을 갱신한다.
    OnlyTickPoseWhenRendered = 4,
};

} // namespace rocks
