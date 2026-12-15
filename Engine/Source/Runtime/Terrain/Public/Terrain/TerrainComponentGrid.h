#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Result.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

// component 묶음의 칸 색인이다(Docs/Design/Terrain 4.4절 TN1f 세부·5.5절 TN1e 세부). 입력 번호를
// sectionBase 행 우선 순서(y 먼저, 그다음 x)로 두고, 칸 좌표(sectionBase / componentSizeQuads)로
// component를 이분 탐색한다. 높이 질의(TerrainHeightQuery)와 편집 데이터 접점(TerrainEditData)이
// 같은 규칙으로 component를 찾는다.
//
// 사용 예:
//   const IntVec2 bases[] = {IntVec2(63, 0), IntVec2(0, 0)};
//   auto grid = TerrainComponentGrid::Create(63, bases);
//   grid.Value().Find(1, 0);            // 0(입력 번호)
//   grid.Value().RowMajorOrder()[0];    // 1 — sectionBase (0, 0)이 먼저다
//
// 수명: sectionBase는 복사한다. 묶음이 바뀌면 다시 만든다. 기본 생성 값은 빈 색인이다.
class ROCKS_TERRAIN_API TerrainComponentGrid {
public:
    TerrainComponentGrid() noexcept = default;

    // 색인을 만든다. 실패(InvalidArgument): 허용 밖 componentSizeQuads(TerrainSizing),
    // sectionBase가 componentSizeQuads의 배수가 아님, sectionBase + componentSizeQuads가 int32를
    // 넘침, 같은 sectionBase 두 번. 할당 실패는 OutOfMemory.
    static Result<TerrainComponentGrid> Create(int32 componentSizeQuads,
                                               Span<const IntVec2> sectionBases) noexcept;

    int32 ComponentSizeQuads() const noexcept {
        return componentSizeQuads_;
    }

    usize Size() const noexcept {
        return sectionBases_.Size();
    }

    // 입력 번호의 sectionBase다. index는 Size()보다 작아야 한다(계약).
    IntVec2 SectionBase(usize index) const noexcept {
        return sectionBases_[index];
    }

    // 칸 (cellX, cellY)의 component 입력 번호다. 없으면 −1이다. O(log N).
    int32 Find(int64 cellX, int64 cellY) const noexcept;

    // 입력 번호들을 sectionBase 행 우선 순서로 준다. 이 객체가 사는 동안 유효하다.
    Span<const int32> RowMajorOrder() const noexcept {
        return Span<const int32>(sorted_.Data(), sorted_.Size());
    }

private:
    int32 componentSizeQuads_ = 0;
    Array<IntVec2> sectionBases_{TerrainAllocator()};
    Array<int32> sorted_{TerrainAllocator()};
};

} // namespace rocks
