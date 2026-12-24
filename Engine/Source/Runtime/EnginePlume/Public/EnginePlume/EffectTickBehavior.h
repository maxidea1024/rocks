#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 효과 컴포넌트의 실효 phase를 정하는 방식이다(Docs/Design/Plume/08-Simulation/
// 08.22-Pu5hWorldAndComponent.ko.md 8.22.6절 — UE ENiagaraTickBehavior). 시스템이
// requireCurrentFrameData 거짓이면 이 값과 관계없이 ForceFirst다.
// - UsePrerequisites: 부착 부모 주 tick phase의 다음 Plume phase(부모 없으면 PrePhysics).
// - UseComponentTickGroup: 컴포넌트 주 tick phase(Physics면 PostPhysics).
// - ForceFirst: PrePhysics.
// - ForceLast: PreRender.
ROCKS_ENUM()
enum class EffectTickBehavior : uint8 {
    UsePrerequisites = 0,
    UseComponentTickGroup = 1,
    ForceFirst = 2,
    ForceLast = 3,
};

} // namespace rocks
