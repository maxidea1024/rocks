#pragma once

#include <AnimationGraph/AnimationGraphValue.h>
#include <AnimationGraph/AnimationValueType.h>
#include <Core/Text/Name.h>
#include <Localization/Text.h>
#include <Meta/Annotations.h>

namespace rocks {

// 게임 코드가 그래프에 주는 값 하나의 선언이다(Docs/Design/AnimationGraph 3.2절). 이름은 에셋
// 안에서 하나뿐이다. 기본값은 type이 쓰는 칸만 의미가 있다.
ROCKS_STRUCT()
struct AnimationGraphParameter {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Parameter") Name name;
    ROCKS_PROPERTY(Edit, Category = "Parameter")
    AnimationValueType type = AnimationValueType::Float;
    ROCKS_PROPERTY(Edit, Category = "Parameter") AnimationGraphValue defaultValue;
    ROCKS_PROPERTY(Edit, Category = "Parameter") Text tooltip;
};

} // namespace rocks
