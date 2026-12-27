#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 본별 블렌드 프로필의 scale을 쓰는 방식이다(Docs/Design/AnimationComposition 7.3절, UE
// EBlendProfileMode와 같은 순서·뜻). 번호는 저장 값이라 바꾸지 않는다.
ROCKS_ENUM()
enum class BoneBlendProfileMode : uint8 {
    // 블렌드 시간에 곱한다. 0.5면 절반의 시간에 끝나고 0이면 바로 끝난다. 1보다 크면 1과 같다.
    TimeFactor = 0,
    // 블렌드 가중에 곱한다.
    WeightFactor = 1,
    // 본마다의 세기(0에서 1)다. 적지 않은 본은 0이다. 애니메이션 블렌드가 쓰고 컴포지션은 쓰지
    // 못한다.
    BlendMask = 2
};

// BoneBlendProfileMode 값의 수다.
inline constexpr uint32 BoneBlendProfileModeCount = 3;

} // namespace rocks
