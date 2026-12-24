#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Transform.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/World/TerrainGroupCell.h>
#include <TerrainTools/World/TerrainGroupFit.h>
#include <TerrainTools/World/TerrainGroupNeighbor.h>

namespace rocks {

class World;
struct TerrainNeighborEdge;

// 지형 하나와 가장자리를 맞대는 같은 LOD 그룹의 지형들이다(Docs/Design/Terrain 9.3.1절). 병합이
// 경계 법선을 구할 때와, 저장된 이웃 줄(TerrainComponentEditData::neighborEdges)이 낡았는지 볼 때
// 쓴다. 방향 번호는 TerrainNeighborEdges와 TerrainComponentKeys::Neighbors의 것이다.
//
// 사용 예:
//   auto found = TerrainGroupNeighbors::Find(world, terrainGuid);
//   if (!found) { return Result<void>::Failure(found.Error()); }
//   const TerrainGroupNeighbors& group = found.Value();
//   if (const auto cell = group.FindCell(key + TerrainComponentKeys::Neighbors[direction])) {
//       const bool current = group.IsRowCurrent(*cell, direction, edge);
//   }
//
// 수명: World를 빌리고 찾은 때의 지형 목록을 든다. 지형이 드나들거나 움직이면 다시 찾는다. 게임
// 스레드 전용이다.
class ROCKS_TERRAINTOOLS_API TerrainGroupNeighbors final {
public:
    // 그룹이 없는 값이다.
    TerrainGroupNeighbors() noexcept = default;

    // 지형의 이웃을 찾는다. 그룹 키가 0이거나 위치를 읽을 수 없는 지형이면 이웃이 없는 값이다.
    // 오류: 지형 색인이나 지형이 없으면 NotFound, 할당 실패 OutOfMemory.
    static Result<TerrainGroupNeighbors> Find(World& world, const Guid& terrainGuid) noexcept;

    // 이웃을 보지 않는 값이다. 어느 칸에도 이웃이 없고 저장된 줄을 모두 둔다. 지형의 위치를 끄는
    // 동안의 병합이 쓴다(TerrainWorldMergeOptions::holdGroups).
    static TerrainGroupNeighbors Held() noexcept;

    // 두 지형이 맞댈 수 있는지 본다. frame은 TerrainWorldSubsystem::TerrainToWorld의 값이다.
    // Fits일 때만 keyOffset을 쓴다(지형의 칸 = 다른 지형의 칸 + keyOffset).
    static TerrainGroupFit Compare(int32 componentSizeQuads, const Transform& frame,
                                   int32 otherSizeQuads, const Transform& otherFrame,
                                   IntVec2& keyOffset) noexcept;

    // component에서 direction 쪽 경계 바깥 줄의 index번 정점이다(그 component의 정점 좌표).
    static IntVec2 OutsideVertex(usize direction, int32 componentSizeQuads, usize index) noexcept;

    // 반대 방향이다.
    static constexpr usize Opposite(usize direction) noexcept {
        return LastDirection - direction;
    }

    // 이웃의 높이 평면((CSQ + 1)²개)에서 direction 쪽 바깥 줄을 out에 담는다. direction은 줄을
    // 적는 component에서 이웃을 보는 방향이다. 오류(out은 비어 있다): 할당 실패 OutOfMemory.
    static Result<void> CopyRow(Span<const uint16> neighborHeights, int32 componentSizeQuads,
                                usize direction, Array<uint16>& out) noexcept;

    // row가 CopyRow의 결과와 같은지다.
    static bool RowMatches(Span<const uint16> neighborHeights, int32 componentSizeQuads,
                           usize direction, Span<const uint16> row) noexcept;

    // 그룹 키가 0이 아닌지다.
    bool InGroup() const noexcept {
        return inGroup_;
    }

    // 맞댈 수 있는 지형들이다(GUID 순).
    Span<const TerrainGroupNeighbor> Terrains() const noexcept {
        return terrains_.View();
    }

    // 지형의 칸 key 자리에 있는 이웃의 component다. 여러 지형에 있으면 GUID가 작은 쪽이다. 이
    // 지형 자신의 component는 보지 않는다.
    Optional<TerrainGroupCell> FindCell(IntVec2 key) const noexcept;

    // 저장된 줄 edge가 cell의 지금 병합 높이인지다. 줄을 준 지형이 cell의 지형이 아니면 거짓이다.
    // 높이를 읽을 수 없는 이웃은 견줄 것이 없어 지형만 본다. 다른 component를 빌린 채 불러도 된다.
    bool IsRowCurrent(const TerrainGroupCell& cell, usize direction,
                      const TerrainNeighborEdge& edge) const noexcept;

    // 그 방향에 지금 이웃이 없을 때 source 지형이 준 줄을 둘지다. source의 레벨이 내려가 World에
    // 없으면 참이다. World에 있는데 그 칸에 없으면 옮겼거나 떠난 것이라 거짓이고, null과 그룹
    // 없음도 거짓이다. 지워진 지형은 내려간 지형과 구별하지 못한다(에디터의 감시자가 비운다).
    bool KeepsRow(const Guid& source) const noexcept;

private:
    static constexpr usize LastDirection = 7;

    World* world_ = nullptr;
    int32 componentSizeQuads_ = 0;
    bool inGroup_ = false;
    bool held_ = false;
    Array<TerrainGroupNeighbor> terrains_{TerrainAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
