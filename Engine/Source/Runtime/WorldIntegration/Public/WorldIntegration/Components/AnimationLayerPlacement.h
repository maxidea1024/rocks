#pragma once

#include <Base/Types.h>

namespace rocks {

// 고른 레이어가 어떻게 됐는지다(SkeletalMeshComponent::DebugAnimationLayer).
enum class AnimationLayerPlacement : uint8 {
    // 고르지 않았거나 되돌렸다. 노드의 기본 그래프다.
    Default,
    // 로드나 함께 고른 것, 다음 갱신을 기다린다.
    Pending,
    // 고른 그래프가 돈다.
    Playing,
    // 도는 그래프에 그런 Layer 노드가 없다.
    NoSuchLayer,
    // 맞지 않아 넣지 못했다. 앞의 것이나 고른 그래프의 옛 판이 돌고 있을 수 있다.
    Rejected,
    // 로드하지 못했다.
    LoadFailed
};

} // namespace rocks
