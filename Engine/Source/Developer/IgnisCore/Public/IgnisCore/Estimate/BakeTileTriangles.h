#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <IgnisCore/Backend/BakeTexelRect.h>
#include <IgnisCore/Scene/BakeScene.h>

namespace rocks::ignis {

// 할당 하나의 삼각형을 tile(BakeTileSize) 칸에 나눠 담은 목록이다(Docs/Design/Ignis 14.10.12절).
// 삼각형이 많은 메시의 큰 라이트맵에서 tile마다 모든 삼각형을 훑지 않게 한다. 목록은 삼각형 번호
// 순서라 표본점 결과는 전부 훑은 것과 같다.
//
// 예:
//   auto tiles = BakeTileTriangles::TryMake(scene, allocation, allocator);
//   auto data = MakeBakeUnitData(scene, unit, tiles.Value(), allocator);
class BakeTileTriangles {
public:
    BakeTileTriangles(BakeTileTriangles&&) noexcept = default;
    BakeTileTriangles& operator=(BakeTileTriangles&&) noexcept = default;

    // 실패: InvalidArgument(번호가 범위 밖이거나 메시에 라이트맵 UV가 없음), OutOfMemory,
    // CapacityExceeded(칸에 담은 수가 uint32를 넘음).
    // 스레드: 장면을 읽기만 한다.
    ROCKS_IGNISCORE_API static Result<BakeTileTriangles>
    TryMake(const BakeScene& scene, uint32 allocation, Allocator& allocator) noexcept;

    uint32 Allocation() const noexcept {
        return allocation_;
    }

    // rect와 겹칠 수 있는 삼각형의 번호다(오름차순). rect는 ListBakeWorkUnits가 나눈 tile이다.
    ROCKS_IGNISCORE_API Span<const uint32> In(const BakeTexelRect& rect) const noexcept;

private:
    explicit BakeTileTriangles(Allocator& allocator) noexcept
        : first_(allocator), triangles_(allocator) {
    }

    ErrorCode Fill(const BakeScene& scene, uint32 allocation) noexcept;

    uint32 allocation_ = 0;
    uint32 tilesPerRow_ = 0;
    // triangles_ 안 칸마다의 시작이다(칸 수 + 1).
    Array<uint32> first_;
    Array<uint32> triangles_;
};

} // namespace rocks::ignis
