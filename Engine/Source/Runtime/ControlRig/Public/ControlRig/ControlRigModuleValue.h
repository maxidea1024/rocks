#pragma once

#include <ControlRig/ControlRigValue.h>
#include <ControlRig/RigValueType.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 모듈의 공개 변수에 기본값 대신 줄 값이다(Docs/Design/ControlRig 18.5절). 타입을 함께 적어, 모듈
// rig가 변수의 타입을 바꾸면 이 값을 쓰지 않고 알린다.
ROCKS_STRUCT()
struct ControlRigModuleValue {
    ROCKS_GENERATED_BODY()

    explicit ControlRigModuleValue(Allocator& allocator) noexcept : value(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Value") Name variable;
    ROCKS_PROPERTY(Edit, Category = "Value") RigValueType type = RigValueType::Float;
    ROCKS_PROPERTY(Edit, Category = "Value") bool isArray = false;
    // type이 Enum일 때 열거형의 전체 이름이다. 예: "rocks::RigSpace"
    ROCKS_PROPERTY(Edit, Category = "Value", EnableIf = "type == RigValueType::Enum") Name enumType;
    ROCKS_PROPERTY(Edit, Category = "Value") ControlRigValue value;
};

} // namespace rocks
