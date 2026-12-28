#pragma once

#include <Base/Types.h>
#include <ControlRig/RigValueType.h>
#include <Meta/Annotations.h>

namespace rocks {

// 메타데이터를 읽고 쓰는 노드의 타입이다(Docs/Design/ControlRig 9.8절). 번호는 RigValueType과 같고
// 열거형만 없다. 저장하는 값이라 번호를 바꾸지 않는다.
ROCKS_ENUM()
enum class RigMetadataType : uint8 {
    Bool = 0,
    Int = 1,
    Float = 2,
    Name = 3,
    Vec2 = 4,
    Vec3 = 5,
    Rotator = 6,
    Quaternion = 7,
    Transform = 8,
    Color = 9,
    Element = 10
};

inline constexpr uint32 RigMetadataTypeCount = 11;

// 핀의 타입이다.
constexpr RigValueType RigPinValueTypeOf(RigMetadataType type) noexcept {
    static_assert(static_cast<uint32>(RigMetadataType::Element) ==
                  static_cast<uint32>(RigValueType::Element));
    return static_cast<RigValueType>(type);
}

} // namespace rocks
