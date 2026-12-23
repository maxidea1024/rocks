#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 효과 컴포넌트가 시스템 warmup 대신 쓸 값이다(UE UNiagaraComponent bOverrideWarmupSettings·
// WarmupTickCount·WarmupTickDelta —
// Docs/Design/Plume/08-Simulation/08.22-Pu5hWorldAndComponent.ko.md 8.22.12절). 인스턴스
// 쓸 수 없는 값(수 < 0 — −1은 인스턴스의 "시스템 값" 표지, 비유한 delta)이면 활성 때 경고하고
// 시스템 값을 쓴다(PUD176).
// - tickCount: warmup tick 수.
// - tickDelta: warmup tick 하나의 시간(초 — UE 기본 1/15).
ROCKS_STRUCT()
struct EffectWarmupOverride {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Warmup", Min = 0,
                   Help = "Number of warmup ticks used instead of the system warmup.")
    int32 tickCount = 0;
    ROCKS_PROPERTY(Edit, Category = "Warmup", Units = "Seconds", Help = "Time of one warmup tick.")
    float tickDelta = 1.0f / 15.0f;
};

} // namespace rocks
