#pragma once

#include <Core/Math/Rotator.h>
#include <Core/Memory/Allocator.h>
#include <SmartObjects/SmartObjectEntranceHandle.h>
#include <Tags/Tag.h>
#include <World/Navigation/NavLocation.h>

namespace rocks {

// 확인한 입구 하나다(UE FSmartObjectSlotEntranceLocationResult — Docs/Design/SmartObject 5.3절).
struct SmartObjectEntranceResult {
    explicit SmartObjectEntranceResult(Allocator& allocator) noexcept : tags(allocator) {
    }

    // navmesh와 바닥에 맞춘 월드 위치다. polyRef는 projectNavigation을 켰을 때만 있다.
    NavLocation location;
    // 들어갈 때는 입구의 방향이고, 나올 때는 그 반대다.
    Rotator<double> rotation;
    // 입구에 적힌 태그다. 자리 자신이면 비었다.
    tags::TagSet tags;
    SmartObjectEntranceHandle entrance;
    // 모든 확인을 통과했다. 거짓이면 location은 실패한 확인 앞까지 맞춘 위치다.
    bool valid = false;
};

} // namespace rocks
