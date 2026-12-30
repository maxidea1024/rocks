#pragma once

#include <ControlRig/RigValueType.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 적은 값을 내는 노드의 속성이다(Docs/Design/ControlRig 10.4절). 핀의 타입을 정한다.
ROCKS_STRUCT()
struct ControlRigConstantProperties {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Constant") RigValueType type = RigValueType::Float;
    ROCKS_PROPERTY(Edit, Category = "Constant") bool isArray = false;
    // type이 Enum일 때 열거형의 전체 이름이다.
    ROCKS_PROPERTY(Edit, Category = "Constant", EnableIf = "type == RigValueType::Enum")
    Name enumType;
};

} // namespace rocks
