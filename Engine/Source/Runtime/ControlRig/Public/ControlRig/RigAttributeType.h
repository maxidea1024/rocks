#pragma once

#include <Base/Types.h>
#include <ControlRig/RigValueType.h>
#include <Meta/Annotations.h>

namespace rocks {

// 애니메이션 속성을 읽고 쓰는 노드의 타입이다(Docs/Design/ControlRig 17.7절). 차례는 Animation
// 모듈의 AnimationAttributeType과 같다. 저장하는 값이라 번호를 바꾸지 않는다.
ROCKS_ENUM()
enum class RigAttributeType : uint8 {
    Float = 0,
    Int = 1,
    Vector = 2,
    Quaternion = 3,
    Transform = 4,
    Text = 5
};

inline constexpr uint32 RigAttributeTypeCount = 6;

// 핀의 타입이다. rig에는 글 타입이 없으므로 글은 Name 핀으로 읽고 쓴다.
constexpr RigValueType RigPinValueTypeOf(RigAttributeType type) noexcept {
    switch (type) {
    case RigAttributeType::Float:
        break;
    case RigAttributeType::Int:
        return RigValueType::Int;
    case RigAttributeType::Vector:
        return RigValueType::Vec3;
    case RigAttributeType::Quaternion:
        return RigValueType::Quaternion;
    case RigAttributeType::Transform:
        return RigValueType::Transform;
    case RigAttributeType::Text:
        return RigValueType::Name;
    }

    return RigValueType::Float;
}

} // namespace rocks
