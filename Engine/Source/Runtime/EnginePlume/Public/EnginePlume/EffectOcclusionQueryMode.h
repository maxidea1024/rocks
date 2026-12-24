#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 효과 가림 질의 방식이다(UE ENiagaraOcclusionQueryMode — 동작은 PU6 렌더러, Docs/Design/Plume/
// 08-Simulation/08.22-Pu5hWorldAndComponent.ko.md 8.22.1절 미룬 필드).
// - Default: 렌더러가 정한다.
// - AlwaysEnabled: 늘 켠다.
// - AlwaysDisabled: 늘 끈다.
ROCKS_ENUM()
enum class EffectOcclusionQueryMode : uint8 {
    Default = 0,
    AlwaysEnabled = 1,
    AlwaysDisabled = 2,
};

} // namespace rocks
