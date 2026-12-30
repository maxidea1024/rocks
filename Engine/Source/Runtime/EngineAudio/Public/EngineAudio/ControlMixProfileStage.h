#pragma once

#include <AudioAssets/Modulation/ControlModulationLimits.h>
#include <Meta/Annotations.h>
#include <Object/AssetId.h>

namespace rocks {

// 저장한 컨트롤 믹스 단계 하나다(ControlMixProfile::stages의 원소 — Docs/Design/AudioSystem
// 3.65.3절). 뜻과 단위는 ControlMixStage와 같다.
ROCKS_STRUCT()
struct ControlMixProfileStage {
    ROCKS_GENERATED_BODY()

    // ControlBus 에셋이다. 파일을 옮기거나 이름을 바꿔도 이어진다.
    ROCKS_PROPERTY() AssetId bus {};
    // 정규화 목표다.
    ROCKS_PROPERTY() float value = 1.0f;
    // 초다(0 이상).
    ROCKS_PROPERTY() float attackSeconds = DefaultControlMixFadeSeconds;
    ROCKS_PROPERTY() float releaseSeconds = DefaultControlMixFadeSeconds;
};

} // namespace rocks
