#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// DirectSet 단계의 원소 수가 무엇을 세는지다(UE ENiagaraDirectDispatchElementType —
// Docs/Design/Plume/08-Simulation/08.32-Pu10aSimulationStages.ko.md 8.32.2절).
// - NumThreads: 띄울 thread 수다. thread 묶음 크기로 올림해 남는 thread는 코드를 돌리지 않는다.
// - NumThreadsNoClipping: 띄울 thread 수지만 남는 thread도 코드를 돌린다(묶음 동기화가 필요할
//   때 — 범위 밖 접근은 쓰는 사람이 막는다).
// - NumGroups: 띄울 thread 묶음 수다(thread 수 = 원소 수 × 묶음 크기).
//
// 사용 예:
//   stage.directDispatchElementType = PlumeDirectDispatchElementType::NumGroups;
ROCKS_ENUM()
enum class PlumeDirectDispatchElementType : uint8 {
    NumThreads = 0,
    NumThreadsNoClipping = 1,
    NumGroups = 2,
};

} // namespace rocks
