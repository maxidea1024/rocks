#pragma once

#include <Base/Types.h>

namespace rocks {

// 입자 버퍼 크기를 정하는 방식이다(UE EParticleAllocationMode,
// Docs/Design/Plume/05-ParametersAndData.ko.md 5.6절).
enum class ParticleAllocationMode : uint8 {
    // 인스턴스들이 보고한 최대 할당의 중앙값으로 미리 잡는다(ParticleAllocationEstimate).
    AutomaticEstimate,
    // preAllocationCount로 미리 잡고 더 필요하면 늘린다.
    ManualEstimate,
    // preAllocationCount를 늘 잡고 그것이 상한이다. 넘는 생성은 버린다(거부 표본 추출처럼 많이
    // 죽는 효과용).
    FixedCount
};

} // namespace rocks
