#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 자세의 저장과 읽기 노드의 속성이다(Docs/Design/AnimationGraph 8.4절). 저장 노드의 이름은 그래프
// 안에서 하나뿐이고, 읽기 노드는 같은 이름의 저장 노드를 읽는다.
ROCKS_STRUCT()
struct AnimationSavedPoseProperties {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Saved Pose") Name name;
};

} // namespace rocks
