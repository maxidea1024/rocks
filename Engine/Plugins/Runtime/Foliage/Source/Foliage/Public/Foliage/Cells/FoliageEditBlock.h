#pragma once

#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Foliage/Cells/FoliageInstance.h>
#include <Foliage/FoliageAllocator.h>

namespace rocks {

// 한 칸에 놓은 식생 가운데 타입 하나의 묶음이다(Docs/Design/Foliage 8.4절 — UE FFoliageInfo).
// 묶음의 번호는 칸의 타입 표(FoliageCellComponent::Types)의 번호와 같다.
struct FoliageEditBlock {
    // 첫 식생 번호다. 0은 "번호 없음"이다.
    static constexpr uint32 FirstId = 1;

    // id 인스턴스의 자리다. 인스턴스가 식생 번호 순이라 이분 탐색이다. 없으면 instances.Size()다.
    ROCKS_FOLIAGE_API usize Find(uint32 id) const noexcept;

    // 식생 번호 순이다.
    Array<FoliageInstance> instances{FoliageAllocator()};
    // 다음에 줄 식생 번호다. 저장하므로 레벨을 다시 열어도 지운 번호를 쓰지 않는다.
    uint32 nextId = FirstId;
    // FoliageCellComponent::BlockRevision의 수다. 저장하지 않는다.
    uint64 revision = 0;
    // FoliageCellComponent::PlacementHash의 결과와 그때의 revision이다. 저장하지 않는다.
    mutable uint64 placementHashRevision = 0;
    mutable ContentHash placementHash{};
};

} // namespace rocks
