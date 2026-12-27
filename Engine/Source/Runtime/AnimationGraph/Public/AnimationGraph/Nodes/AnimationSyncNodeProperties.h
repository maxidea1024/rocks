#pragma once

#include <AnimationGraph/AnimationSyncRole.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// Sync 노드의 속성이다(Docs/Design/AnimationGraph 18.2절, UE FAnimNode_Sync).
ROCKS_STRUCT()
struct AnimationSyncNodeProperties {
    ROCKS_GENERATED_BODY()

    // 비우면 컴파일하지 못한다.
    ROCKS_PROPERTY(Edit, Category = "Sync") Name syncGroup;
    ROCKS_PROPERTY(Edit, Category = "Sync") AnimationSyncRole syncRole = AnimationSyncRole::CanLead;
};

} // namespace rocks
