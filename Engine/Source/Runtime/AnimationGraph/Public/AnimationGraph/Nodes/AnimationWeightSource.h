#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 섞는 가중을 어디에서 얻는지다(Docs/Design/AnimationGraph 14.9절, UE EAnimAlphaInputType). 번호는
// 저장 값이라 바꾸지 않는다.
ROCKS_ENUM()
enum class AnimationWeightSource : uint8 {
    // Weight 핀의 값이다.
    Float = 0,
    // Enabled 핀이 참이면 1, 거짓이면 0으로 정한 시간 동안 바뀐다.
    Bool ROCKS_ENUMERATOR(DisplayName = "Boolean") = 1,
    // 마지막 결과의 애니메이션 커브다. 핀이 없다.
    Curve ROCKS_ENUMERATOR(DisplayName = "Animation Curve") = 2
};

inline constexpr uint32 AnimationWeightSourceCount = 3;

} // namespace rocks
