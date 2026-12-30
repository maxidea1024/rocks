#pragma once

#include <Base/Types.h>
#include <ControlRig/RigValueType.h>
#include <Meta/Annotations.h>

namespace rocks {

// Random 노드가 뽑는 값의 타입이다(Docs/Design/ControlRig 10.9절). 저장하는 값이라 번호를 바꾸지
// 않는다.
ROCKS_ENUM()
enum class RigRandomType : uint8 {
    Int = 0,
    Float = 1,
    Vec3 = 2
};

inline constexpr uint32 RigRandomTypeCount = 3;

// 핀의 타입이다.
constexpr RigValueType RigPinValueTypeOf(RigRandomType type) noexcept {
    constexpr RigValueType Types[RigRandomTypeCount] = {RigValueType::Int, RigValueType::Float,
                                                        RigValueType::Vec3};
    return Types[static_cast<uint32>(type)];
}

} // namespace rocks
