#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 컴포지션 재생의 상태가 바뀐 종류다(Docs/Design/AnimationComposition 6.7절). 재생마다 마지막
// 통지는 Ended나 NotStarted 중 정확히 하나다.
ROCKS_ENUM(ScriptType)
enum class AnimationCompositionChangeKind : uint8 {
    // 재생이 실제로 시작했다(UE OnMontageStarted).
    Started = 0,
    // 블렌드 아웃을 시작했다(UE OnMontageBlendingOut).
    BlendingOut = 1,
    // 블렌드 인이 끝났다(UE OnMontageBlendedIn).
    BlendedIn = 2,
    // 다른 섹션으로 갔거나 같은 섹션을 다시 시작했다(UE OnMontageSectionChanged).
    SectionChanged = 3,
    // 재생이 끝났다(UE OnMontageEnded).
    Ended = 4,
    // 시작하기 전에 취소됐거나 로드하지 못했다.
    NotStarted = 5,
};

} // namespace rocks
