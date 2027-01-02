#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>

namespace rocks {

// 구울 대신 하나의 소스다. 나머지 값은 같은 번호의 HlodDataValues::actors에 있다.
struct HlodPlannedStandIn {
    explicit HlodPlannedStandIn(Allocator& allocator) noexcept : sources(allocator) {
    }

    // 단계 0이면 HlodCollectedSources::cells의 번호다.
    uint32 collected = 0;
    // 단계 1 이상이면 소스가 되는 앞 단계 대신의 번호다(entity 순).
    Array<uint32> sources;
    // 대신이 보이기 시작하는 거리(cm)다.
    double visibleDistance = 0.0;
};

} // namespace rocks
