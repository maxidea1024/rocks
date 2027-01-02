#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 효과 채널 쓰기 포트가 tick마다 잡을 원소 수를 정하는 방식이다(UE
// ENiagaraDataChannelAllocationMode —
// Docs/Design/Plume/12-GameplayIntegration/12.15-Pu11c1ChannelPorts.ko.md 12.15.5절). 값은 UE
// 차례와 같다.
// - Static: allocationCount개를 잡는다.
// - Dynamic: UE처럼 쓸 수 없다(UE Allocate가 꺼짐). 쿠킹 Warning이고 실행은 0개다.
ROCKS_ENUM()
enum class PlumeChannelAllocationMode : uint8 {
    Static = 0,
    Dynamic = 1,
};

} // namespace rocks
