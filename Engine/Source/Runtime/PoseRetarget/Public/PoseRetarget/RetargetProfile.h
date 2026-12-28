#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <PoseRetarget/RetargetOverride.h>

namespace rocks {

// 같은 리타깃을 상황에 따라 조금 다르게 쓰는 설정의 묶음이다(Docs/Design/PoseRetarget 5.2절 — UE
// FRetargetOverrideSet). 예: 무기를 든 동안 손의 IK를 끈다. 켤 프로필은 게임이 고르고
// (RetargetBuildOptions::profiles), 고르지 않으면 isActiveByDefault인 것을 켠다. 여럿을 켜면 차례로
// 덮는다.
ROCKS_STRUCT()
struct RetargetProfile {
    ROCKS_GENERATED_BODY()

    explicit RetargetProfile(Allocator& allocator) noexcept : overrides(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Profile") Name name;
    // 이 프로필보다 먼저 켤 프로필이다.
    ROCKS_PROPERTY(Edit, Category = "Profile") Name parent;
    ROCKS_PROPERTY(Edit, Category = "Profile", DisplayName = "Active By Default")
    bool isActiveByDefault = false;

    // 참이면 그쪽의 리타깃 pose를 바꾼다. 이름을 비우면 메시의 기준 pose다.
    ROCKS_PROPERTY(Edit, Category = "Retarget Poses") bool changesSourcePose = false;
    ROCKS_PROPERTY(Edit, Category = "Retarget Poses", EnableIf = "changesSourcePose")
    Name sourcePose;
    ROCKS_PROPERTY(Edit, Category = "Retarget Poses") bool changesTargetPose = false;
    ROCKS_PROPERTY(Edit, Category = "Retarget Poses", EnableIf = "changesTargetPose")
    Name targetPose;

    // 적은 차례대로 쓴다. 같은 칸이면 뒤의 것이 이긴다.
    ROCKS_PROPERTY(Edit, Category = "Overrides") Array<RetargetOverride> overrides;
};

} // namespace rocks
