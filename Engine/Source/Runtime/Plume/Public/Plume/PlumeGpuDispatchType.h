#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 시뮬레이션 단계 GPU dispatch의 차원이다(UE ENiagaraGpuDispatchType —
// Docs/Design/Plume/08-Simulation/08.32-Pu10aSimulationStages.ko.md 8.32.2절).
// - OneD·TwoD·ThreeD: 원소를 X, XY, XYZ로 나눈다(기본 thread 묶음 64·1·1, 8·8·1, 4·4·4).
// - Custom: thread 수를 따로 정한다. UE처럼 편집기 목록에 나오지 않고 반복 포트가 낼 때만 쓴다.
//
// 사용 예:
//   stage.directDispatchType = PlumeGpuDispatchType::TwoD;
ROCKS_ENUM()
enum class PlumeGpuDispatchType : uint8 {
    OneD = 0,
    TwoD = 1,
    ThreeD = 2,
    Custom ROCKS_ENUMERATOR(Hidden) = 3,
};

} // namespace rocks
