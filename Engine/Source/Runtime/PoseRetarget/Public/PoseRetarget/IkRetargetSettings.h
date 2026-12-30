#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <PoseRetarget/RetargetIkChainSettings.h>

namespace rocks {

// IK step의 설정이다(Docs/Design/PoseRetarget 4.1절 — UE
// FIKRetargetRunIKRigOpSettings).
ROCKS_STRUCT()
struct IkRetargetSettings {
    ROCKS_GENERATED_BODY()

    explicit IkRetargetSettings(Allocator& allocator) noexcept : chains(allocator) {
    }

    // 적지 않은 사슬은 기본값이다. 같은 사슬을 두 번 적으면 앞의 것을 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Chains") Array<RetargetIkChainSettings> chains;
};

} // namespace rocks
