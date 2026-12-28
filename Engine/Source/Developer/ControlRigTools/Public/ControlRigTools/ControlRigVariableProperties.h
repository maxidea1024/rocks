#pragma once

#include <ControlRig/RigValueType.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 변수를 읽고 쓰는 노드의 속성이다. 타입은 에셋의 변수와 같아야 한다. 핀이 속성만으로 정해지도록
// 함께 적는다.
ROCKS_STRUCT()
struct ControlRigVariableProperties {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Variable") Name name;
    ROCKS_PROPERTY(Edit, Category = "Variable") RigValueType type = RigValueType::Float;
    ROCKS_PROPERTY(Edit, Category = "Variable") bool isArray = false;
    // type이 Enum일 때 열거형의 전체 이름이다.
    ROCKS_PROPERTY(Edit, Category = "Variable", EnableIf = "type == RigValueType::Enum")
    Name enumType;
    // 이 노드가 있는 함수의 지역 변수인지다. 아니면 rig의 변수다.
    ROCKS_PROPERTY(Edit, Category = "Variable") bool isLocal = false;
};

} // namespace rocks
