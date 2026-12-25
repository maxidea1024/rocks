#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

struct TerrainSplineIndices;
struct TerrainSplineNetwork;

// 점마다 이어진 segment의 끝들이다(Docs/Design/Terrain 8.12.6절). segment의 두 끝이 저마다 자리
// 하나고(segment · 2 + 끝, 시작이 0), 한 점의 자리는 segment의 목록 순서로 이어진다.
//
// 사용 예:
//   for (uint32 slot = links.First(point); slot != TerrainSplineLinks::None;
//        slot = links.Next(slot)) {
//       visit(TerrainSplineLinks::SegmentOf(slot), links.FarPoint(slot));
//   }
//
// 수명: network를 빌리지 않는다. 값이 바뀌면 다시 만든다.
class ROCKS_TERRAINTOOLS_API TerrainSplineLinks final {
public:
    static constexpr uint32 None = NumericLimits<uint32>::Max();

    // 오류: 할당 실패(비어 있다).
    Result<void> Build(const TerrainSplineNetwork& network) noexcept;

    // point의 첫 자리와 slot 다음의 자리다. 없으면 None이다.
    uint32 First(uint32 point) const noexcept;
    uint32 Next(uint32 slot) const noexcept {
        return nexts_[slot];
    }

    // point에 이어진 끝의 수다. 자기에게 이어진 segment는 둘로 센다.
    uint32 Count(uint32 point) const noexcept;

    static constexpr uint32 SegmentOf(uint32 slot) noexcept {
        return slot / 2;
    }

    // 같은 segment의 반대쪽 끝의 자리다.
    static constexpr uint32 FarSlot(uint32 slot) noexcept {
        return slot ^ 1;
    }

    static constexpr bool IsStart(uint32 slot) noexcept {
        return slot % 2 == 0;
    }

    // slot의 점이다. 없는 점이면 None이다.
    uint32 PointOf(uint32 slot) const noexcept {
        return points_[slot];
    }

    uint32 FarPoint(uint32 slot) const noexcept {
        return PointOf(FarSlot(slot));
    }

    // chosen의 점에서 이어진 점 모두와, segment에서 이어진 segment 모두를 뒤에 더한다. 번호는 모두
    // network의 것이어야 한다. 오류: 할당 실패(일부만 더했을 수 있다).
    Result<void> AddConnected(TerrainSplineIndices& chosen) const noexcept;

private:
    // 점마다의 첫 자리다.
    Array<uint32> heads_{TerrainAllocator()};
    // 자리마다의 다음 자리와 점이다.
    Array<uint32> nexts_{TerrainAllocator()};
    Array<uint32> points_{TerrainAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
