#pragma once

#include <Base/Types.h>

namespace rocks {

// ScaleSpawnCount가 원소 배율을 바꾸는 방법이다(UE ENDIDataChannelSpawnScaleMode — Docs/Design/
// Plume/12-GameplayIntegration/12.15-Pu11c1ChannelPorts.ko.md 12.15.7절). 값은 Plume enum
// `PlumeChannelSpawnScaleMode`의 VM 값이다.
// - Override: 배율을 이 값으로 바꾼다.
// - Scale: 배율에 곱한다(0.5 두 번이면 0.25).
enum class PlumeChannelSpawnScaleMode : int32 {
    Override = 0,
    Scale = 1,
};

} // namespace rocks
