#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Result.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

// proxy 하나의 component를 Polyte 메시로 그릴 묶음으로 나눈 것이다(Docs/Design/Terrain 16.3절).
// 자리는 지형의 절대 칸 번호로 정한다: component를 더하거나 지워도 다른 묶음이 그대로다. UE는
// component의 수로 자른다(이름 있는 차이 — TND46).
//
// 사용 예:
//   auto groups = TerrainPolyteGroups::Create(proxy.componentSizeQuads, sectionBases);
//   for (usize index = 0; index < groups.Value().Count(); ++index) {
//       for (const int32 component : groups.Value().Components(index)) { Use(component); }
//   }
//
// 수명: 입력을 복사한다. 묶음이 바뀌면 다시 만든다. 기본 생성 값은 묶음이 없는 것이다.
class ROCKS_TERRAIN_API TerrainPolyteGroups {
public:
    TerrainPolyteGroups() noexcept = default;

    // 묶음 한 변의 component 수다. 큰 component는 적게 묶어 메시 하나의 삼각형이 208만 개를 넘지
    // 않게 한다. componentSizeQuads는 TerrainSizing이 허용하는 값이어야 한다.
    //
    // 예: Side(63) == 8, Side(254) == 4, Side(510) == 2.
    static constexpr int32 Side(int32 componentSizeQuads) noexcept {
        if (componentSizeQuads <= FullSideMaxQuads) {
            return FullSide;
        }

        return componentSizeQuads <= 2 * FullSideMaxQuads + 1 ? FullSide / 2 : FullSide / 4;
    }

    // component의 칸(sectionBase ÷ componentSizeQuads)이 드는 묶음의 칸이다. 음수도 내린다. side는
    // Side()의 값이다.
    //
    // 예: GroupCell({-1, 9}, 8) == {-1, 1}.
    static constexpr IntVec2 GroupCell(IntVec2 componentCell, int32 side) noexcept {
        return IntVec2(FloorToGroup(componentCell.x, side), FloorToGroup(componentCell.y, side));
    }

    // component가 드는 묶음의 메시 원점이다(지형의 절대 quad 좌표). 묶음 칸의 첫 자리라서 그 자리에
    // component가 없어도 같고, component를 더하거나 지워도 바뀌지 않는다. componentCell은
    // IsPlaceable이어야 한다.
    //
    // 예: OriginQuads({9, -1}, 63) == {504, -504}.
    static constexpr IntVec2 OriginQuads(IntVec2 componentCell, int32 componentSizeQuads) noexcept {
        const int32 side = Side(componentSizeQuads);
        const IntVec2 group = GroupCell(componentCell, side);
        return IntVec2(group.x * side * componentSizeQuads, group.y * side * componentSizeQuads);
    }

    // 그 칸의 component와 묶음의 원점이 모두 int32 quad 좌표에 드는지다.
    //
    // 예: !IsPlaceable({INT32_MIN / 63, 0}, 63) — component는 들지만 묶음의 원점이 넘는다.
    static constexpr bool IsPlaceable(IntVec2 componentCell, int32 componentSizeQuads) noexcept {
        const int32 side = Side(componentSizeQuads);
        const IntVec2 group = GroupCell(componentCell, side);
        return IsPlaceableAxis(componentCell.x, group.x, side, componentSizeQuads) &&
               IsPlaceableAxis(componentCell.y, group.y, side, componentSizeQuads);
    }

    // 나눈다. 오류: 허용 밖 componentSizeQuads, 그 배수가 아니거나 겹치거나
    // IsPlaceable이 아닌 sectionBase InvalidArgument, 할당 실패.
    static Result<TerrainPolyteGroups> Create(int32 componentSizeQuads,
                                              Span<const IntVec2> sectionBases) noexcept;

    // 묶음의 수다. 묶음은 칸의 행 우선(y 먼저, 그다음 x) 순서다. 빈 묶음은 없다.
    usize Count() const noexcept {
        return ranges_.Size();
    }

    // group번 묶음의 칸이다. group은 Count()보다 작아야 한다(계약).
    IntVec2 Cell(usize group) const noexcept {
        return ranges_[group].cell;
    }

    // group번 묶음의 component 입력 번호다. 칸의 행 우선 순서이고 첫 번호가 묶음의 첫 component다.
    // 이 객체가 사는 동안 유효하다.
    Span<const int32> Components(usize group) const noexcept {
        const Range& range = ranges_[group];
        return Span<const int32>(order_.Data() + range.start, range.count);
    }

private:
    static constexpr int32 FullSide = 8;
    static constexpr int32 FullSideMaxQuads = 127;

    struct Range {
        IntVec2 cell{};
        usize start = 0;
        usize count = 0;
    };

    static constexpr bool IsPlaceableAxis(int32 cell, int32 group, int32 side,
                                          int32 quads) noexcept {
        const int64 origin = static_cast<int64>(group) * side * quads;
        const int64 end = (static_cast<int64>(cell) + 1) * quads;
        return origin >= NumericLimits<int32>::Min() && end <= NumericLimits<int32>::Max();
    }

    static constexpr int32 FloorToGroup(int32 value, int32 side) noexcept {
        const int32 group = value / side;
        return value % side < 0 ? group - 1 : group;
    }

    Array<Range> ranges_{TerrainAllocator()};
    Array<int32> order_{TerrainAllocator()};
};

} // namespace rocks
