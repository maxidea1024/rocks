#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 모듈 의존을 평가하는 단계다(UE ENiagaraModuleDependencyUsage). PlumeModuleDependency::
// evaluateUsageMask의 bit 번호다.
ROCKS_ENUM()
enum class PlumeModuleDependencyUsage : uint8 {
    // 잘못된 값 자리다(UE와 같은 0 — bit로 쓰지 않는다).
    None = 0,
    // 생성 단계에서 부를 때.
    Spawn = 1,
    // 갱신 단계에서 부를 때.
    Update = 2,
    // 이벤트 처리에서 부를 때.
    Event = 3,
    // 시뮬레이션 단계에서 부를 때.
    SimulationStage = 4,
};

// 모든 단계에서 평가하는 mask다(UE FNiagaraModuleDependency 기본).
inline constexpr uint32 PlumeModuleDependencyAllUsages =
    (1u << static_cast<uint32>(PlumeModuleDependencyUsage::Spawn)) |
    (1u << static_cast<uint32>(PlumeModuleDependencyUsage::Update)) |
    (1u << static_cast<uint32>(PlumeModuleDependencyUsage::Event)) |
    (1u << static_cast<uint32>(PlumeModuleDependencyUsage::SimulationStage));

} // namespace rocks
