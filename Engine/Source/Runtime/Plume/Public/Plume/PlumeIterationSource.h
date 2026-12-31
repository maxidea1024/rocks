#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 시뮬레이션 단계가 무엇을 돌며 실행하는지다(UE ENiagaraIterationSource —
// Docs/Design/Plume/08-Simulation/08.32-Pu10aSimulationStages.ko.md 8.32.2절).
// - Particles: 살아 있는 입자마다 한 번 돈다.
// - DataPort: 반복 포트(격자·렌더 타깃 — PU10c)가 정한 원소마다 돈다.
// - DirectSet: 단계의 elementCount 값(1–3차원)만큼 돈다.
//
// 사용 예:
//   stage.iterationSource = PlumeIterationSource::DirectSet;
ROCKS_ENUM()
enum class PlumeIterationSource : uint8 {
    Particles = 0,
    DataPort = 1,
    DirectSet = 2,
};

} // namespace rocks
