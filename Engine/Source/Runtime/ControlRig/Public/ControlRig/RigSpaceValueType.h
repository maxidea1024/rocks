#pragma once

#include <Base/Types.h>
#include <ControlRig/RigValueType.h>
#include <Meta/Annotations.h>

namespace rocks {

// rig와 World 사이에서 옮기는 값의 뜻이다(Docs/Design/ControlRig 9.3절). 저장하는 값이라 번호를
// 바꾸지 않는다.
ROCKS_ENUM()
enum class RigSpaceValueType : uint8 {
    Position = 0,
    // 방향과 길이다. 원점의 자리는 더하지 않는다.
    Vector = 1,
    Rotation = 2,
    Transform = 3
};

inline constexpr uint32 RigSpaceValueTypeCount = 4;

// 핀의 타입이다.
constexpr RigValueType RigPinValueTypeOf(RigSpaceValueType type) noexcept {
    constexpr RigValueType Types[RigSpaceValueTypeCount] = {
        RigValueType::Vec3, RigValueType::Vec3, RigValueType::Quaternion, RigValueType::Transform};
    return Types[static_cast<uint32>(type)];
}

} // namespace rocks
