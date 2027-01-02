#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Plume/PlumeTypeId.h>

namespace rocks {

// 매개변수 컬렉션 레이아웃의 매개변수 하나다(Docs/Design/Plume/12-GameplayIntegration/
// 12.12-Pu11a2CollectionRuntime.ko.md 12.12.3절).
// - name: 전체 이름 "NPC.<namespace>.<이름>"(자산 철자)이다.
// - offset·size: 값 byte의 자리와 크기다(PlumeStoredParameter 값 꼴 — position은 double 3개
//   24 byte, double은 8 byte, 그 밖은 타입 layout byte). Object·DataPort는 size 0이다.
// - objectSlot: Object·DataPort 타입의 객체 표 번호다. 그 밖은 −1이다.
//
// 수명: 값 타입이다(옮길 수 있고 복사할 수 없다).
struct PlumeCollectionLayoutEntry {
    explicit PlumeCollectionLayoutEntry(Allocator& allocator) noexcept : name(allocator) {
    }

    String name;
    PlumeTypeId type;
    uint32 offset = 0;
    uint32 size = 0;
    int32 objectSlot = -1;
};

} // namespace rocks
