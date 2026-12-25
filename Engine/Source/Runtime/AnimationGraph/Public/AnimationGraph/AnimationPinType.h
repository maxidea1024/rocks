#pragma once

#include <AnimationGraph/AnimationValueType.h>
#include <Base/Types.h>

namespace rocks {

// 핀에 흐르는 것의 타입이다(Docs/Design/AnimationGraph 4.1절). 앞의 여섯은 AnimationValueType과
// 번호가 같다. 문서 도메인의 핀 타입 번호로도 쓴다.
enum class AnimationPinType : uint8 {
    Bool = 0,
    Int = 1,
    Float = 2,
    Vec2 = 3,
    Vec3 = 4,
    Name = 5,
    // 뼈 자세다. 값이 아니라서 값 자리를 갖지 않는다.
    Pose = 6
};

inline constexpr uint32 AnimationPinTypeCount = 7;

constexpr AnimationPinType ToAnimationPinType(AnimationValueType type) noexcept {
    return static_cast<AnimationPinType>(type);
}

constexpr bool IsAnimationValuePin(AnimationPinType type) noexcept {
    return static_cast<uint32>(type) < AnimationValueTypeCount;
}

// IsAnimationValuePin이 참인 타입만 넘긴다.
constexpr AnimationValueType ToAnimationValueType(AnimationPinType type) noexcept {
    return static_cast<AnimationValueType>(type);
}

} // namespace rocks
