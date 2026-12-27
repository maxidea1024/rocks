#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 관성 노드의 속성이다(Docs/Design/AnimationGraph 15.8절, UE FAnimNode_Inertialization).
ROCKS_STRUCT()
struct AnimationInertializeNodeProperties {
    ROCKS_GENERATED_BODY()

    // 요청에 본별 블렌드 프로필이 없을 때 쓴다. 비어 있으면 모든 본이 함께 바뀐다.
    ROCKS_PROPERTY(Edit, Category = "Inertialization", DisplayName = "Default Blend Profile")
    Name boneProfile;
};

} // namespace rocks
