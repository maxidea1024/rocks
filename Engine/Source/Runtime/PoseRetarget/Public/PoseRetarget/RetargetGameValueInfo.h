#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <PoseRetarget/RetargetGameValueKind.h>

namespace rocks {

// 리타깃 에셋이 게임에서 받는 값 하나다(Docs/Design/PoseRetarget 5.2절 — UE
// FRetargetVariableContainer의 변수). 프로필의 RetargetOverride::gameValue가 이름으로 부른다. 값은
// RetargetInput::gameValues로 준다.
ROCKS_STRUCT()
struct RetargetGameValueInfo {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Game Value") Name name;
    ROCKS_PROPERTY(Edit, Category = "Game Value")
    RetargetGameValueKind kind = RetargetGameValueKind::Number;
};

} // namespace rocks
