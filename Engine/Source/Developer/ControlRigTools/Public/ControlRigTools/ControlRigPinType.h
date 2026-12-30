#pragma once

#include <Base/Types.h>
#include <ControlRig/RigValueType.h>
#include <NodeGraph/NodeTypeDescriptor.h>

namespace rocks {

// rig 문서의 핀 타입 번호다(Docs/Design/ControlRig 8.4절). 값 타입마다 단일 값과 배열이 번호 둘을
// 쓰고, 그 뒤에 아래의 셋, 그 뒤에 열거형마다 둘이 온다. 열거형의 번호는 ControlRigPinTypeTable이
// 정하고 실행할 때마다 다를 수 있다. 문서에는 이름을 저장한다.
//
// RigValueType::Enum의 번호 둘은 어느 열거형인지 모르는 핀이다. 같은 번호끼리도 잇지 못한다.
inline constexpr nodegraph::PinTypeId RigExecutionPinType = RigValueTypeCount * 2;
inline constexpr nodegraph::PinTypeId RigAnyPinType = RigExecutionPinType + 1;
inline constexpr nodegraph::PinTypeId RigAnyArrayPinType = RigExecutionPinType + 2;
inline constexpr nodegraph::PinTypeId RigFirstEnumPinType = RigExecutionPinType + 3;

constexpr nodegraph::PinTypeId RigPinTypeOf(RigValueType type, bool isArray) noexcept {
    return static_cast<nodegraph::PinTypeId>(type) * 2 + (isArray ? 1 : 0);
}

// 타입이 정해진 값의 핀인지다.
constexpr bool IsRigValuePinType(nodegraph::PinTypeId type) noexcept {
    return type < RigExecutionPinType ||
           (type >= RigFirstEnumPinType && type != nodegraph::UnresolvedPinType);
}

constexpr bool IsRigAnyPinType(nodegraph::PinTypeId type) noexcept {
    return type == RigAnyPinType || type == RigAnyArrayPinType;
}

constexpr bool IsRigEnumPinType(nodegraph::PinTypeId type) noexcept {
    return IsRigValuePinType(type) && type >= RigFirstEnumPinType;
}

// 어느 열거형인지 모르는 핀이다.
constexpr bool IsRigUnknownEnumPinType(nodegraph::PinTypeId type) noexcept {
    return type / 2 == static_cast<nodegraph::PinTypeId>(RigValueType::Enum);
}

constexpr bool IsRigArrayPinType(nodegraph::PinTypeId type) noexcept {
    if (type == RigAnyArrayPinType) {
        return true;
    }

    const nodegraph::PinTypeId first = type < RigExecutionPinType ? 0 : RigFirstEnumPinType;
    return IsRigValuePinType(type) && (type - first) % 2 != 0;
}

// 값 핀의 원소의 타입이다.
constexpr RigValueType RigPinValueType(nodegraph::PinTypeId type) noexcept {
    return type < RigExecutionPinType ? static_cast<RigValueType>(type / 2) : RigValueType::Enum;
}

// 원소가 같고 배열인지만 다른 타입이다. 실행 핀은 그대로다.
constexpr nodegraph::PinTypeId RigPinTypeAs(nodegraph::PinTypeId type, bool isArray) noexcept {
    if (type == RigExecutionPinType || type == nodegraph::UnresolvedPinType) {
        return type;
    }

    return type - (IsRigArrayPinType(type) ? 1 : 0) + (isArray ? 1 : 0);
}

// from의 값을 to에 이을 수 있는지다. 둘 다 값 핀이다. 같은 타입이거나 저절로 바꾸는 타입이다:
// Bool을 Int와 Float로, Int를 Float로, Quaternion과 Rotator를 서로. 배열은 바꾸지 않는다.
constexpr bool CanConnectRigPinTypes(nodegraph::PinTypeId from, nodegraph::PinTypeId to) noexcept {
    if (!IsRigValuePinType(from) || !IsRigValuePinType(to) || IsRigUnknownEnumPinType(from) ||
        IsRigUnknownEnumPinType(to)) {
        return false;
    }

    if (from == to) {
        return true;
    }

    if (IsRigArrayPinType(from) || IsRigArrayPinType(to)) {
        return false;
    }

    const RigValueType source = RigPinValueType(from);
    const RigValueType target = RigPinValueType(to);
    return (source == RigValueType::Bool &&
            (target == RigValueType::Int || target == RigValueType::Float)) ||
           (source == RigValueType::Int && target == RigValueType::Float) ||
           (source == RigValueType::Quaternion && target == RigValueType::Rotator) ||
           (source == RigValueType::Rotator && target == RigValueType::Quaternion);
}

} // namespace rocks
