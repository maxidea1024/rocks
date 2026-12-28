#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 컨트롤이 갖는 값의 종류다(UE ERigControlType).
ROCKS_ENUM()
enum class RigControlType : uint8 {
    Bool,
    Int,
    // 기준 축의 이동이다.
    Float,
    // 세 축에 같은 크기다.
    ScaleFloat,
    // 기준 축에 수직인 평면의 이동이다.
    Vec2,
    Position,
    Scale,
    Rotator,
    // 이동, 각도 셋, 크기다.
    Transform
};

// 값이 갖는 수의 개수다.
constexpr uint32 RigControlNumberCount(RigControlType type) noexcept {
    switch (type) {
    case RigControlType::Bool:
    case RigControlType::Int:
    case RigControlType::Float:
    case RigControlType::ScaleFloat:
        return 1;
    case RigControlType::Vec2:
        return 2;
    case RigControlType::Position:
    case RigControlType::Scale:
    case RigControlType::Rotator:
        return 3;
    case RigControlType::Transform:
        return 9;
    }

    return 0;
}

} // namespace rocks
