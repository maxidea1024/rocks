#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 본별 섞기의 층이 어느 본을 덮는지 정하는 방법이다(Docs/Design/AnimationGraph 14.8절, UE
// ELayeredBoneBlendMode). 번호는 저장 값이라 바꾸지 않는다.
ROCKS_ENUM()
enum class AnimationLayerMode : uint8 {
    // 층에 적은 본과 그 아래다.
    Branch = 0,
    // 스켈레톤의 블렌드 마스크다.
    Mask = 1
};

inline constexpr uint32 AnimationLayerModeCount = 2;

} // namespace rocks
