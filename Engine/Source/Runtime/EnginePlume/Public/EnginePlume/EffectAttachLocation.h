#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// SpawnEffectAttached가 인자 변환을 다루는 방식이다(Docs/Design/Plume/08-Simulation/
// 08.24-Pu5h4SpawnFunctions.ko.md 8.24.2절 — UE EAttachLocation::Type).
// - KeepRelativeOffset: 변환이 부착점 기준 상대 변환이다.
// - KeepWorldPosition: 변환이 월드 변환이다(붙인 뒤에도 그 자리에 있다).
// - SnapToTarget: 위치·회전은 상대 값, 크기는 월드 크기다(부모 크기와 관계없이 변환 크기).
// - SnapToTargetIncludingScale: KeepRelativeOffset과 같다(크기도 상대 값).
ROCKS_ENUM(ScriptType)
enum class EffectAttachLocation : uint8 {
    KeepRelativeOffset = 0,
    KeepWorldPosition = 1,
    SnapToTarget = 2,
    SnapToTargetIncludingScale = 3,
};

} // namespace rocks
