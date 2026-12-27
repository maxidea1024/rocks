#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 애니메이션 그래프가 다루는 값의 타입이다(Docs/Design/AnimationGraph 4.1절). 번호는 저장하는
// 값이라 바꾸지 않는다.
ROCKS_ENUM()
enum class AnimationValueType : uint8 {
    Bool = 0,
    Int = 1,
    Float = 2,
    Vec2 = 3,
    Vec3 = 4,
    Name = 5
};

inline constexpr uint32 AnimationValueTypeCount = 6;

} // namespace rocks
