#pragma once

#include <Base/Types.h>
#include <ControlRig/RigValueType.h>
#include <Meta/Annotations.h>

namespace rocks {

// Noise 노드가 내는 값의 타입이다(Docs/Design/ControlRig 10.9절). 저장하는 값이라 번호를 바꾸지
// 않는다.
ROCKS_ENUM()
enum class RigNoiseType : uint8 {
    Float = 0,
    Vec3 = 1
};

inline constexpr uint32 RigNoiseTypeCount = 2;

// 핀의 타입이다.
constexpr RigValueType RigPinValueTypeOf(RigNoiseType type) noexcept {
    constexpr RigValueType Types[RigNoiseTypeCount] = {RigValueType::Float, RigValueType::Vec3};
    return Types[static_cast<uint32>(type)];
}

} // namespace rocks
