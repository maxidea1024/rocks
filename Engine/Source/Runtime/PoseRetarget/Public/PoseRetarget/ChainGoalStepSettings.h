#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <PoseRetarget/ChainGoalSettings.h>

namespace rocks {

// 사슬에서 목표를 다시 만드는 step의 설정이다(Docs/Design/PoseRetarget 4.2절 — UE
// FIKRetargetIKChainsOpSettings).
ROCKS_STRUCT()
struct ChainGoalStepSettings {
    ROCKS_GENERATED_BODY()

    explicit ChainGoalStepSettings(Allocator& allocator) noexcept : chains(allocator) {
    }

    // 적지 않은 사슬은 기본값이다. 같은 사슬을 두 번 적으면 앞의 것을 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Chains") Array<ChainGoalSettings> chains;
};

} // namespace rocks
