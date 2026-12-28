#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <PoseRetarget/RetargetChainSettings.h>

namespace rocks {

// 사슬의 움직임을 옮기는 step의 설정이다(Docs/Design/PoseRetarget 3.2절 — UE
// FIKRetargetFKChainsOpSettings).
ROCKS_STRUCT()
struct ChainRetargetSettings {
    ROCKS_GENERATED_BODY()

    explicit ChainRetargetSettings(Allocator& allocator) noexcept : chains(allocator) {
    }

    // 적지 않은 사슬은 기본값으로 옮긴다. 같은 사슬을 두 번 적으면 앞의 것을 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Chains") Array<RetargetChainSettings> chains;
};

} // namespace rocks
