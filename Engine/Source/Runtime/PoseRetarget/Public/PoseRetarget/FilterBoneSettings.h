#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 떨리는 본의 회전을 부드럽게 하는 step의 설정이다(Docs/Design/PoseRetarget 4.3절 — UE
// FIKRetargetFilterBoneOpSettings).
ROCKS_STRUCT()
struct FilterBoneSettings {
    ROCKS_GENERATED_BODY()

    explicit FilterBoneSettings(Allocator& allocator) noexcept : bones(allocator) {
    }

    // 대상의 본이다. 아래의 본은 따라간다.
    ROCKS_PROPERTY(Edit, Category = "Bones") Array<Name> bones;
    // 거른 회전으로 섞는 정도다(0–1). 0이면 아무것도 하지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Filter", Min = 0, Max = 1) float alpha = 1.0f;
    // 거의 멈춰 있을 때 남기는 진동수다. 낮을수록 부드럽고 늦다.
    ROCKS_PROPERTY(Edit, Category = "Filter", Min = 0, Units = "Hertz")
    float cutoffFrequency = 1.5f;
    // 빨리 돌 때 덜 거르는 정도다. 클수록 빠른 움직임을 바로 따라간다. 0.3–0.8이 알맞다.
    ROCKS_PROPERTY(Edit, Category = "Filter", Min = 0) float responsiveness = 0.5f;
    // 도는 속도를 거르는 진동수다. 움직이기 시작하거나 멈출 때 출렁이면 낮춘다.
    ROCKS_PROPERTY(Edit, Category = "Filter", Min = 0, Units = "Hertz")
    float velocityCutoffFrequency = 20.0f;
};

} // namespace rocks
