#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <PoseRetarget/StretchChainSettings.h>

namespace rocks {

// 사슬을 늘이는 step의 설정이다(Docs/Design/PoseRetarget 4.3절 — UE
// FIKRetargetStretchChainOpSettings).
ROCKS_STRUCT()
struct StretchChainStepSettings {
    ROCKS_GENERATED_BODY()

    explicit StretchChainStepSettings(Allocator& allocator) noexcept : chains(allocator) {
    }

    // 적지 않은 사슬은 그대로 둔다. 같은 사슬을 두 번 적으면 앞의 것을 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Chains") Array<StretchChainSettings> chains;
};

} // namespace rocks
