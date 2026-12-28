#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <PoseRetarget/AlignPoleSettings.h>

namespace rocks {

// 무릎과 팔꿈치가 향하는 쪽을 원본에 맞추는 step의 설정이다(Docs/Design/PoseRetarget 4.3절 — UE
// FIKRetargetAlignPoleVectorOpSettings).
ROCKS_STRUCT()
struct AlignPoleStepSettings {
    ROCKS_GENERATED_BODY()

    explicit AlignPoleStepSettings(Allocator& allocator) noexcept : chains(allocator) {
    }

    // 전체 세기다(0–1). 0이면 아무것도 하지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Chains", Min = 0, Max = 1) float alpha = 1.0f;
    // 적지 않은 사슬은 그대로 둔다. 같은 사슬을 두 번 적으면 앞의 것을 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Chains") Array<AlignPoleSettings> chains;
};

} // namespace rocks
