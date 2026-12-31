#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 시뮬레이션 단계를 어느 프레임에 돌리는지다(UE ENiagaraSimStageExecuteBehavior —
// Docs/Design/Plume/08-Simulation/08.32-Pu10aSimulationStages.ko.md 8.32.2절).
// - Always: 매 프레임 돈다.
// - OnSimulationReset: 시뮬레이션을 처음부터 다시 시작한 프레임에만 돈다.
// - NotOnSimulationReset: 다시 시작한 프레임만 빼고 돈다.
//
// 사용 예:
//   stage.executeBehavior = PlumeSimStageExecuteBehavior::OnSimulationReset;
ROCKS_ENUM()
enum class PlumeSimStageExecuteBehavior : uint8 {
    Always = 0,
    OnSimulationReset = 1,
    NotOnSimulationReset = 2,
};

} // namespace rocks
