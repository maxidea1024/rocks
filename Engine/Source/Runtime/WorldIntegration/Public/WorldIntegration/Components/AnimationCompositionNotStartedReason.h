#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 기다리던 컴포지션 재생을 시작하지 못한 이유다(Docs/Design/AnimationComposition 6.9절).
ROCKS_ENUM(ScriptType)
enum class AnimationCompositionNotStartedReason : uint8 {
    // NotStarted 통지가 아니다.
    None = 0,
    // 기다리는 동안 정지했다.
    Stopped = 1,
    // 같은 그룹의 나중 재생이 대신했다.
    Replaced = 2,
    // 컴포지션이나 메시를 로드하거나 읽지 못했다. 메모리가 모자란 것도 여기다.
    LoadFailed = 3,
    // 메시와 스켈레톤이 다르다.
    SkeletonMismatch = 4,
    // 로드하고 보니 섹션, 위치, 블렌드가 잘못됐다.
    InvalidOptions = 5,
    // 메시를 바꿨거나 컴포넌트를 해제했다.
    ComponentReset = 6,
};

} // namespace rocks
