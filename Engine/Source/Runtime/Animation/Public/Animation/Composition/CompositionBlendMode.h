#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 재생을 시작하거나 끝낼 때 동작을 바꾸는 방식이다(Docs/Design/AnimationComposition 7.4절, UE
// EMontageBlendMode와 같은 순서·뜻). 번호는 저장 값이라 바꾸지 않는다.
ROCKS_ENUM()
enum class CompositionBlendMode : uint8 {
    // 두 동작을 함께 평가해 가중으로 섞는다.
    Standard = 0,
    // 새 동작으로 바로 바꾸고, 바꾼 순간의 자세 차이와 속도를 블렌드 시간 동안 줄인다.
    Inertial = 1
};

// CompositionBlendMode 값의 수다.
inline constexpr uint32 CompositionBlendModeCount = 2;

} // namespace rocks
