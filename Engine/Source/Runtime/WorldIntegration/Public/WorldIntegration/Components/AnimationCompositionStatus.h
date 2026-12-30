#pragma once

#include <AnimationRuntime/Composition/AnimationCompositionPlayStatus.h>

namespace rocks {

// SkeletalMeshComponent가 돌려주는 재생 하나의 지금 상태다(Docs/Design/AnimationComposition 6.1절).
struct AnimationCompositionStatus : AnimationCompositionPlayStatus {
    // 컴포지션이나 메시의 로드를 기다린다. 참이면 asset, playRate, paused만 뜻이 있다.
    bool loading = false;
};

} // namespace rocks
