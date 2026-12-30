#pragma once

#include <Base/Guid.h>
#include <ControlRig/ControlRigValue.h>
#include <ControlRig/RigValueType.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// rig 함수의 입력이나 출력 하나다(Docs/Design/ControlRig 16.2절).
ROCKS_STRUCT()
struct ControlRigFunctionPin {
    ROCKS_GENERATED_BODY()

    explicit ControlRigFunctionPin(Allocator& allocator) noexcept : defaultValue(allocator) {
    }

    // 함수 안에서 하나뿐이다. 핀의 이름이 이것에서 나오므로 name을 바꿔도 연결이 남는다.
    ROCKS_PROPERTY() Guid id;
    ROCKS_PROPERTY(Edit, Category = "Pin") Name name;
    ROCKS_PROPERTY(Edit, Category = "Pin") RigValueType type = RigValueType::Float;
    ROCKS_PROPERTY(Edit, Category = "Pin") bool isArray = false;
    // type이 Enum일 때 열거형의 전체 이름이다. 예: "rocks::RigSpace"
    ROCKS_PROPERTY(Edit, Category = "Pin", EnableIf = "type == RigValueType::Enum")
    Name enumType;
    // 핀에 적지도 잇지도 않았을 때의 값이다.
    ROCKS_PROPERTY(Edit, Category = "Pin") ControlRigValue defaultValue;
};

} // namespace rocks
