#pragma once

#include <AudioAssets/Modulation/ControlModulationLimits.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>

// 제어 버스 믹스의 단계 하나다(Docs/Design/AudioSystem 3.53.2절, UE FSoundControlBusMixStage·
// FSoundModulationMixValue).
//
// 참조 struct다(ObjectRef — Hard): StructRefArray의 원소로만 둔다.
namespace rocks {

class ControlBus;

ROCKS_STRUCT()
struct ControlMixStage {
    ROCKS_GENERATED_BODY()

    explicit ControlMixStage(Allocator& allocator) noexcept {
        (void)allocator;
    }

    ROCKS_PROPERTY(Edit, Category = "Stage") ObjectRef<ControlBus> bus;
    // 정규화 목표다(UE TargetValue).
    ROCKS_PROPERTY(Edit, Category = "Stage") float value = 1.0f;
    // 초(≥ 0)다: 버스 기본값에서 목표까지, 목표에서 기본값까지.
    ROCKS_PROPERTY(Edit, Category = "Stage", Min = 0, Units = "Seconds")
    float attackTime = DefaultControlMixFadeSeconds;
    ROCKS_PROPERTY(Edit, Category = "Stage", Min = 0, Units = "Seconds")
    float releaseTime = DefaultControlMixFadeSeconds;
};

} // namespace rocks
