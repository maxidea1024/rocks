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
    Pose = 6,
    // 상태 기계의 구조다(16.3절). 자료가 흐르지 않고, 컴파일러가 상태와 전이의 관계로 읽는다.
    // State는 상태와 전이의 출발을, Transition은 전이와 입구의 목적지를 잇는다.
    State = 7,
    Transition = 8
};

inline constexpr uint32 AnimationPinTypeCount = 9;

constexpr AnimationPinType ToAnimationPinType(AnimationValueType type) noexcept {
    return static_cast<AnimationPinType>(type);
}

constexpr bool IsAnimationValuePin(AnimationPinType type) noexcept {
    return static_cast<uint32>(type) < AnimationValueTypeCount;
}

// 상태 기계의 구조 핀인지다.
constexpr bool IsAnimationStructuralPin(AnimationPinType type) noexcept {
    return type == AnimationPinType::State || type == AnimationPinType::Transition;
}

// IsAnimationValuePin이 참인 타입만 넘긴다.
constexpr AnimationValueType ToAnimationValueType(AnimationPinType type) noexcept {
    return static_cast<AnimationValueType>(type);
}

} // namespace rocks
