#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>

namespace rocks {

// 묶을 때 값이다(Docs/Design/Plume/12-GameplayIntegration/12.12-Pu11a2CollectionRuntime.ko.md
// 12.12.6절 PUD543 — UE Bind의 한 번 복사). 인스턴스를 묶는 순간 저장소가 dirty면(반영 전 Set이
// 있음) written 사본과 그때 revision을 둔다. 인스턴스는 저장소 revision이 revision과 같은 동안
// published 대신 bytes를 읽고, 다음 반영 뒤로는 사본을 놓는다(active 거짓).
//
// 수명: 인스턴스가 저장소 차례로 갖는다.
struct PlumeCollectionSnapshot {
    explicit PlumeCollectionSnapshot(Allocator& allocator) noexcept : bytes(allocator) {
    }

    Array<uint8> bytes;
    uint64 revision = 0;
    bool active = false;
};

} // namespace rocks
