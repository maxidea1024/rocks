#pragma once

#include <ControlRig/ControlRigValue.h>
#include <ControlRig/RigValueType.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Localization/Text.h>
#include <Meta/Annotations.h>

namespace rocks {

// rig의 변수 하나다(Docs/Design/ControlRig 3.2절). 이벤트가 끝나도 값이 남는다. 이름은 rig 안에서
// 하나뿐이다.
ROCKS_STRUCT()
struct ControlRigVariable {
    ROCKS_GENERATED_BODY()

    explicit ControlRigVariable(Allocator& allocator) noexcept : defaultValue(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Variable") Name name;
    ROCKS_PROPERTY(Edit, Category = "Variable") RigValueType type = RigValueType::Float;
    ROCKS_PROPERTY(Edit, Category = "Variable") bool isArray = false;
    // type이 Enum일 때 열거형의 전체 이름이다. 예: "rocks::RigSpace"
    ROCKS_PROPERTY(Edit, Category = "Variable", EnableIf = "type == RigValueType::Enum")
    Name enumType;
    // 게임과 애니메이션 그래프가 값을 넣을 수 있는지다.
    ROCKS_PROPERTY(Edit, Category = "Variable") bool isPublic = false;
    ROCKS_PROPERTY(Edit, Category = "Variable") ControlRigValue defaultValue;
    ROCKS_PROPERTY(Edit, Category = "Variable") Text tooltip;
};

} // namespace rocks
