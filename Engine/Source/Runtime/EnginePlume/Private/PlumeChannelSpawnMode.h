#pragma once

#include <Base/Types.h>

namespace rocks {

// 채널 생성 함수가 원소 생성 수를 바꾸는 방법이다(UE ENDIDataChannelSpawnMode — Docs/Design/Plume/
// 12-GameplayIntegration/12.15-Pu11c1ChannelPorts.ko.md 12.15.7절). 값은 Plume enum
// `PlumeChannelSpawnMode`의 VM 값이다.
// - Override: 그 원소 수를 이 호출 값으로 바꾼다.
// - Accumulate: 그 원소 수에 더한다.
// - None: 아무것도 하지 않는다.
enum class PlumeChannelSpawnMode : int32 {
    Override = 0,
    Accumulate = 1,
    None = 2,
};

} // namespace rocks
