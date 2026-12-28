#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <PoseRetarget/RetargetForwardAxis.h>
#include <PoseRetarget/StrideDirectionSource.h>
#include <PoseRetarget/StrideWarpGoalSettings.h>

namespace rocks {

// 보폭을 늘이거나 줄이는 step의 설정이다(Docs/Design/PoseRetarget 4.2절 — UE
// FIKRetargetStrideWarpingOpSettings). 예: 초속 200cm로 걷는 클립을 초속 260cm로 움직이는
// 캐릭터에 쓰면 warpForwards를 1.3으로 둔다.
ROCKS_STRUCT()
struct StrideWarpGoalStepSettings {
    ROCKS_GENERATED_BODY()

    explicit StrideWarpGoalStepSettings(Allocator& allocator) noexcept : chains(allocator) {
    }

    // 전체 세기다(0–1). 0이면 아무것도 하지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Goals", Min = 0, Max = 1) float alpha = 1.0f;

    // 지금의 앞 방향을 무엇에서 구하는지다.
    ROCKS_PROPERTY(Edit, Category = "Direction")
    StrideDirectionSource directionSource = StrideDirectionSource::Goals;
    // 리타깃 pose에서 메시의 앞이다.
    ROCKS_PROPERTY(Edit, Category = "Direction")
    RetargetForwardAxis forwardAxis = RetargetForwardAxis::PositiveY;
    // Chain일 때 보는 대상 사슬이다. 보통 척추다. 원본과 짝짓지 않은 사슬이어도 된다.
    ROCKS_PROPERTY(Edit, Category = "Direction",
                   EnableIf = "directionSource == StrideDirectionSource::Chain")
    Name directionChain;

    // 앞뒤로 늘이는 비율이다. 1보다 작으면 보폭이 짧아진다.
    ROCKS_PROPERTY(Edit, Category = "Warp", Min = 0) float warpForwards = 1.0f;
    // 목표를 옆으로 미는 거리다(cm). 양수면 바깥으로, 음수면 가운데로 간다.
    ROCKS_PROPERTY(Edit, Category = "Warp", Units = "Centimeters") float sidewaysOffset = 0.0f;
    // 가운데에서 목표들을 벌리는 비율이다. 1보다 작으면 모인다.
    ROCKS_PROPERTY(Edit, Category = "Warp", Min = 0) float warpSplay = 1.0f;

    // 적지 않은 사슬도 기본값으로 듣는다. 같은 사슬을 두 번 적으면 앞의 것을 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Chains") Array<StrideWarpGoalSettings> chains;
};

} // namespace rocks
