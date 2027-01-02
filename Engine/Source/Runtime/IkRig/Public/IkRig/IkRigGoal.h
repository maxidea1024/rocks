#pragma once

#include <Base/Compiler.h>
#include <Core/Text/Name.h>
#include <IkRig/IkRigGoalPreview.h>
#include <Meta/Annotations.h>

namespace rocks {

// rig가 받는 목표 하나다(Docs/Design/IkRig 5.1절 — UE UIKRigEffectorGoal). 게임은 name으로 값을
// 준다. 값을 주지 않은 목표는 입력 pose의 본 자리에 머문다.
ROCKS_STRUCT()
struct IkRigGoal {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Goal") Name name;
    // 목표를 놓을 본이다.
    ROCKS_PROPERTY(Edit, Category = "Goal") Name bone;
#if ROCKS_WITH_EDITOR_DATA
    ROCKS_PROPERTY(EditorOnly, Edit, Category = "Goal") IkRigGoalPreview preview;
#endif
};

} // namespace rocks
