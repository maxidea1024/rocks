#pragma once

#include <Base/Types.h>

namespace rocks {

// 가산 블렌드의 미리 보기 바탕이 어디까지 준비됐는지다(SkeletalMeshComponent::PreviewBaseState —
// Docs/Design/AnimationBlend 10.7절).
enum class PreviewBaseClipState : uint8 {
    // 바탕을 주지 않았다. 참조 pose에 더한다.
    None = 0,
    // 클립이나 메시의 로드를 기다린다. 전의 바탕이 있으면 그것을 쓴다.
    Loading = 1,
    Ready = 2,
    // 쓸 수 없는 바탕이라 참조 pose에 더한다. 이유는 Warning에 있다.
    Failed = 3,
};

} // namespace rocks
