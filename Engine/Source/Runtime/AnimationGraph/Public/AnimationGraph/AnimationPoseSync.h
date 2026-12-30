#pragma once

#include <AnimationGraph/AnimationSyncRole.h>
#include <Core/Text/Name.h>

namespace rocks {

// 아래의 재생이 AnimationSyncMethod::Graph로 받는 동기 그룹이다(AnimationPoseUpdate::sync).
struct AnimationPoseSync {
    // 비어 있으면 그룹이 없다.
    Name group;
    AnimationSyncRole role = AnimationSyncRole::CanLead;
};

} // namespace rocks
