#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>

namespace rocks {

// 지형 칸 키(sectionBase / component quad 수)의 공용 계산이다(Docs/Design/Terrain 7.9.3절).
//
// 사용 예:
//   for (const IntVec2& offset : TerrainComponentKeys::Neighbors) {
//       const ObjectHandle neighbor = info.FindComponent(key + offset);
//   }
//   HashSet<uint64> cells(TerrainAllocator());
//   auto added = cells.Add(TerrainComponentKeys::Pack(key));
struct TerrainComponentKeys {
    static constexpr usize NeighborCount = 8;

    // 여덟 이웃까지의 차이다(행 우선).
    static constexpr IntVec2 Neighbors[NeighborCount] = {
        IntVec2(-1, -1), IntVec2(0, -1), IntVec2(1, -1), IntVec2(-1, 0),
        IntVec2(1, 0),   IntVec2(-1, 1), IntVec2(0, 1),  IntVec2(1, 1)};

    // 해시 테이블의 키로 쓰는 값이다. 서로 다른 칸은 값이 다르다.
    static constexpr uint64 Pack(IntVec2 key) noexcept {
        constexpr uint32 HalfBits = 32;
        return (static_cast<uint64>(static_cast<uint32>(key.x)) << HalfBits) |
               static_cast<uint64>(static_cast<uint32>(key.y));
    }

    // 행 우선(y 먼저) 순서다.
    static constexpr bool Less(IntVec2 left, IntVec2 right) noexcept {
        return left.y != right.y ? left.y < right.y : left.x < right.x;
    }
};

} // namespace rocks
