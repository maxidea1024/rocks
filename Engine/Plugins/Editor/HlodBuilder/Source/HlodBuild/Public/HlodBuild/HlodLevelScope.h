#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// HLOD 소스를 모으는 Level 하나다. 주 Level과, 그 셀에 합쳐지는 레벨 인스턴스마다 하나다.
struct HlodLevelScope {
    static constexpr uint32 NoOuter = NumericLimits<uint32>::Max();

    ObjectHandle level;
    AssetId asset;
    // 이 레벨을 놓은 Actor가 든 scope의 번호다. 주 Level이면 NoOuter다.
    uint32 outer = NoOuter;
    // 거짓이면 안의 Actor를 모두 뺀다. 이 레벨을 놓은 Actor와 그 바깥의 includeInHlod를 모두 본다.
    bool includesInHlod = true;
    // 층을 고르지 않은 안쪽 Actor의 층이다. 이 레벨을 놓은 Actor와 그 바깥에서 가장 안쪽 것이다.
    // 비면 맵의 기본 층을 쓴다.
    AssetId layer;
};

} // namespace rocks
