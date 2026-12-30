// LOD 그룹 이웃 시험이다(Docs/Design/Terrain 9.3.1절 — 에디터 데이터 빌드): 두 지형을 맞댈 수 있는
// 조건, 나눈 지형의 경계 법선이 한 지형과 같음(변, 모서리, 자기 이웃 칸의 첫 줄), 저장하는 줄,
// 이웃의 병합 예약이 한 번으로 끝남, 이웃이 없을 때 저장된 줄을 두거나 버리기, 세 지형 겹침, 이웃을
// 보지 않는 병합.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <TerrainTools/World/TerrainComponentKeys.h>
#include <TerrainTools/World/TerrainGroupNeighbors.h>
#include <TerrainTools/World/TerrainWorldMergeOptions.h>
#include <TestSupport/Test.h>

#include "TerrainGroupTestSupport.h"

namespace rocks::test::terrain_group_neighbors_tests_file {

using namespace terrain_group;

namespace {

constexpr uint16 NeighborsRaised = 45000;
// TerrainNeighborEdges의 (+1, 0) 방향이다.
constexpr usize NeighborsRight = 4;
// 이 World에 없는 지형이다.
constexpr Guid NeighborsUnknown{0x6e65696768626f72ull, 1};

Transform NeighborsFrame(const Vec3d& location) noexcept {
    return Transform(Quatd::Identity(), location, Vec3d(100.0, 100.0, 100.0));
}

TerrainGroupFit NeighborsCompare(const Transform& other, int32 otherQuads = PartsQuads) noexcept {
    IntVec2 offset{};
    return TerrainGroupNeighbors::Compare(PartsQuads, NeighborsFrame(Vec3d::Zero()), otherQuads,
                                          other, offset);
}

// 이웃 시험이 World에서 레벨을 내릴 때 쓰는 프레임 시간이다.
constexpr double NeighborsTickSeconds = 1.0 / 60.0;

// 지형에 예약된 병합을 처리하고 그룹 이웃 예약 수를 돌려준다(실패는 -1).
int64 NeighborsMerge(World& world, const Guid& guid,
                     const TerrainWorldMergeOptions& options = {}) noexcept {
    OpsNoPaintLayers paint;
    auto merged = TerrainWorldMerge::Process(world, guid, paint, TerrainTestCollision(),
                                             world.Access(), options);
    return merged ? static_cast<int64>(merged.Value().groupNeighbors) : -1;
}

bool NeighborsRequest(World& world, const Guid& guid) noexcept {
    return world.GetSubsystem<TerrainWorldSubsystem>()
        ->RequestFullMerge(guid, TerrainMergeKind::Heightmap)
        .IsOk();
}

bool NeighborsPending(World& world, const Guid& guid) noexcept {
    return world.GetSubsystem<TerrainWorldSubsystem>()->HasMergeRequests(guid);
}

// 조각들을 만들어 한 그룹에 넣고, 예약이 없어질 때까지 병합한다. 모두 합친 지형의 값을 whole에
// 읽는다.
template <usize Count>
bool NeighborsBuild(World& world, const GroupPiece (&pieces)[Count], int32 wholeX, int32 wholeY,
                    Guid (&guids)[Count], Array<PartsValues>& whole) noexcept {
    const Guid all = GroupCreatePiece(world, GroupPiece{IntVec2{0, 0}, wholeX, wholeY});
    if (all == Guid{} || !PartsRead(world, all, whole)) {
        return false;
    }

    for (usize index = 0; index < Count; ++index) {
        guids[index] = GroupCreatePiece(world, pieces[index]);
        if (guids[index] == Guid{} || !GroupSetKey(world, guids[index], GroupKey) ||
            !NeighborsRequest(world, guids[index])) {
            return false;
        }
    }

    // 처음 병합한 조각은 뒤 조각의 병합이 한 번 더 예약한다.
    constexpr uint32 Passes = 2;
    for (uint32 pass = 0; pass < Passes; ++pass) {
        for (const Guid& guid : guids) {
            if (NeighborsPending(world, guid) && NeighborsMerge(world, guid) < 0) {
                return false;
            }
        }
    }

    for (const Guid& guid : guids) {
        if (NeighborsPending(world, guid)) {
            return false;
        }
    }

    return true;
}

} // namespace

TEST(TerrainTools_GroupFit) {
    const double length = GroupComponentLength;
    IntVec2 offset{};
    CHECK(TerrainGroupNeighbors::Compare(PartsQuads, NeighborsFrame(Vec3d(700.0, 0.0, 0.0)),
                                         PartsQuads, NeighborsFrame(Vec3d(-1400.0, 2100.0, 0.0)),
                                         offset) == TerrainGroupFit::Fits);
    CHECK(offset == IntVec2(-3, 3));
    CHECK(NeighborsCompare(NeighborsFrame(Vec3d(length, 0.0, 0.0))) == TerrainGroupFit::Fits);
    CHECK(NeighborsCompare(NeighborsFrame(Vec3d(length, 0.0, 0.0)), PartsQuads * 2) ==
          TerrainGroupFit::ComponentSize);
    CHECK(NeighborsCompare(NeighborsFrame(Vec3d(length + 100.0, 0.0, 0.0))) ==
          TerrainGroupFit::Grid);
    CHECK(NeighborsCompare(NeighborsFrame(Vec3d(0.0, length * 0.5, 0.0))) == TerrainGroupFit::Grid);
    CHECK(NeighborsCompare(NeighborsFrame(Vec3d(length, 0.0, 10.0))) == TerrainGroupFit::Height);

    Transform other = NeighborsFrame(Vec3d(length, 0.0, 0.0));
    other.scale.z = 50.0;
    CHECK(NeighborsCompare(other) == TerrainGroupFit::Scale);
    other.scale = Vec3d(100.0, 100.5, 100.0);
    CHECK(NeighborsCompare(other) == TerrainGroupFit::Scale);
    other.scale = Vec3d(0.0, 100.0, 100.0);
    CHECK(NeighborsCompare(other) == TerrainGroupFit::Scale);

    other = NeighborsFrame(Vec3d(length, 0.0, 0.0));
    other.rotation = Quatd::FromUnitAxisAngle(Vec3d(0.0, 0.0, 1.0), 0.01);
    CHECK(NeighborsCompare(other) == TerrainGroupFit::Rotation);
    // q와 -q는 같은 회전이다.
    other.rotation = Quatd(0.0, 0.0, 0.0, -1.0);
    CHECK(NeighborsCompare(other) == TerrainGroupFit::Fits);

    // 0 scale인 두 지형은 서로 같아도 맞댈 수 없다.
    Transform flat = NeighborsFrame(Vec3d::Zero());
    flat.scale = Vec3d(100.0, 100.0, 0.0);
    CHECK(TerrainGroupNeighbors::Compare(PartsQuads, flat, PartsQuads, flat, offset) ==
          TerrainGroupFit::Scale);
}

// 바깥 줄은 이웃의 경계 다음 줄이다. 방향마다 한 지형의 좌표로 확인한다.
TEST(TerrainTools_GroupRows) {
    for (usize direction = 0; direction < TerrainNeighborEdges::DirectionCount; ++direction) {
        const IntVec2 step = TerrainComponentKeys::Neighbors[direction];
        CHECK(TerrainComponentKeys::Neighbors[TerrainGroupNeighbors::Opposite(direction)] ==
              IntVec2(-step.x, -step.y));
        // 이웃의 높이를 가운데 component의 정점 좌표로 적는다.
        Array<uint16> heights(TerrainAllocator());
        REQUIRE(heights.TryResize(PartsVerts * PartsVerts));
        const auto code = [](int32 x, int32 y) noexcept {
            return static_cast<uint16>(1000 + (y + PartsQuads) * 100 + x + PartsQuads);
        };
        for (usize vertex = 0; vertex < heights.Size(); ++vertex) {
            heights[vertex] = code(static_cast<int32>(vertex % PartsVerts) + step.x * PartsQuads,
                                   static_cast<int32>(vertex / PartsVerts) + step.y * PartsQuads);
        }

        Array<uint16> row(TerrainAllocator());
        REQUIRE(TerrainGroupNeighbors::CopyRow(heights.View(), PartsQuads, direction, row));
        REQUIRE(row.Size() == TerrainNeighborEdges::EdgeLength(direction, PartsQuads));
        for (usize index = 0; index < row.Size(); ++index) {
            const int32 along = static_cast<int32>(index);
            const int32 x = step.x == 0 ? along : step.x < 0 ? -1 : PartsQuads + 1;
            const int32 y = step.y == 0 ? along : step.y < 0 ? -1 : PartsQuads + 1;
            CHECK(row[index] == code(x, y));
            CHECK(TerrainGroupNeighbors::OutsideVertex(direction, PartsQuads, index) ==
                  IntVec2(x, y));
        }

        CHECK(TerrainGroupNeighbors::RowMatches(heights.View(), PartsQuads, direction, row.View()));
        ++row[row.Size() - 1];
        CHECK(
            !TerrainGroupNeighbors::RowMatches(heights.View(), PartsQuads, direction, row.View()));
        CHECK(!TerrainGroupNeighbors::RowMatches(heights.View(), PartsQuads, direction,
                                                 Span<const uint16>()));
    }
}

// 지형 넷이 한 점에서 만난다. 변과 모서리의 법선이 한 지형과 같다.
TEST(TerrainTools_GroupNormalsMatchOneTerrain) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture(WorldKind::Editor);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    const GroupPiece pieces[] = {
        {IntVec2{0, 0}, 1, 1}, {IntVec2{1, 0}, 1, 1}, {IntVec2{0, 1}, 1, 1}, {IntVec2{1, 1}, 1, 1}};
    Guid guids[4];
    Array<PartsValues> whole(TerrainAllocator());
    REQUIRE(NeighborsBuild(world, pieces, 2, 2, guids, whole));
    for (usize index = 0; index < 4; ++index) {
        CHECK(GroupMatches(whole, world, guids[index], pieces[index].first));
        CHECK(GroupRowCount(world, guids[index], IntVec2{0, 0}) == 3);
    }

    // 그룹을 나가 다시 병합하면 줄이 없어지고 법선이 한 지형과 달라진다.
    REQUIRE(GroupSetKey(world, guids[0], 0));
    REQUIRE(NeighborsRequest(world, guids[0]));
    CHECK(NeighborsMerge(world, guids[0]) == 0);
    CHECK(GroupRowCount(world, guids[0], IntVec2{0, 0}) == 0);
    CHECK(!GroupMatches(whole, world, guids[0], pieces[0].first));
    CHECK(logs.ToolWarnings() == 0 && logs.ToolErrors() == 0);
}

// 여러 칸짜리 지형이다. 한 칸을 병합하며 쓰는 자기 이웃 칸의 첫 줄도 다른 지형의 높이를 쓴다.
TEST(TerrainTools_GroupNormalsKeepOwnNeighbors) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture(WorldKind::Editor);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    const GroupPiece pieces[] = {{IntVec2{0, 0}, 2, 2}, {IntVec2{2, 0}, 2, 2}};
    Guid guids[2];
    Array<PartsValues> whole(TerrainAllocator());
    REQUIRE(NeighborsBuild(world, pieces, 4, 2, guids, whole));
    auto* subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    const IntVec2 keys[] = {IntVec2{1, 0}, IntVec2{0, 1}, IntVec2{1, 1}, IntVec2{0, 0}};
    for (usize terrain = 0; terrain < 2; ++terrain) {
        for (const IntVec2 key : keys) {
            REQUIRE(subsystem->RequestMerge(guids[terrain],
                                            PartsComponent(world, guids[terrain], key),
                                            TerrainMergeKind::Heightmap));
            CHECK(NeighborsMerge(world, guids[terrain]) == 0);
            CHECK(GroupMatches(whole, world, guids[0], pieces[0].first));
            CHECK(GroupMatches(whole, world, guids[1], pieces[1].first));
        }
    }

    // 안쪽을 보는 방향에는 줄이 없다.
    CHECK(GroupRowCount(world, guids[0], IntVec2{0, 0}) == 0);
    CHECK(GroupRowCount(world, guids[0], IntVec2{1, 0}) == 2);
    CHECK(logs.ToolWarnings() == 0 && logs.ToolErrors() == 0);
}

// 이웃이 읽는 줄이 바뀌면 이웃만 한 번 더 병합하고, 그 줄이 아니면 예약하지 않는다.
TEST(TerrainTools_GroupEditReachesNeighbor) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture(WorldKind::Editor);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    const GroupPiece pieces[] = {{IntVec2{0, 0}, 1, 1}, {IntVec2{1, 0}, 1, 1}};
    Guid guids[2];
    Array<PartsValues> whole(TerrainAllocator());
    REQUIRE(NeighborsBuild(world, pieces, 2, 1, guids, whole));
    TerrainDiscardChangeSink sink;

    // 가운데 정점은 이웃이 읽지 않는다.
    const TerrainVertexRect middle{IntVec2{3, 3}, IntVec2{3, 3}};
    REQUIRE(GroupWriteHeights(world, guids[1], middle, NeighborsRaised, sink));
    CHECK(NeighborsMerge(world, guids[1]) == 0);
    CHECK(!NeighborsPending(world, guids[0]));

    const TerrainVertexRect beside{IntVec2{1, 2}, IntVec2{1, 5}};
    REQUIRE(GroupWriteHeights(world, guids[1], beside, NeighborsRaised, sink));
    CHECK(NeighborsMerge(world, guids[1]) == 1);
    CHECK(NeighborsPending(world, guids[0]));
    CHECK(!NeighborsPending(world, guids[1]));
    const TerrainInfo* neighbor = PartsInfo(world, guids[0]);
    REQUIRE(neighbor->ModifiedProxyCount() == 1);
    CHECK(neighbor->ModifiedProxyAt(0) == neighbor->Owner());
    CHECK(NeighborsMerge(world, guids[0]) == 0);
    CHECK(!NeighborsPending(world, guids[1]));

    // 한 지형에 같은 편집을 한 것과 같다.
    const Guid all = GroupCreatePiece(world, GroupPiece{IntVec2{0, 0}, 2, 1});
    REQUIRE(all != Guid{});
    const TerrainVertexRect wholeMiddle{IntVec2{PartsQuads + 3, 3}, IntVec2{PartsQuads + 3, 3}};
    const TerrainVertexRect wholeBeside{IntVec2{PartsQuads + 1, 2}, IntVec2{PartsQuads + 1, 5}};
    REQUIRE(GroupWriteHeights(world, all, wholeMiddle, NeighborsRaised, sink));
    REQUIRE(GroupWriteHeights(world, all, wholeBeside, NeighborsRaised, sink));
    REQUIRE(NeighborsMerge(world, all) == 0);
    REQUIRE(PartsRead(world, all, whole));
    CHECK(GroupMatches(whole, world, guids[0], pieces[0].first));
    CHECK(GroupMatches(whole, world, guids[1], pieces[1].first));
    CHECK(logs.ToolWarnings() == 0 && logs.ToolErrors() == 0);
}

// 다른 그룹의 지형은 이웃이 아니다. World에 있으면서 떠난 이웃의 줄은 병합이 버린다.
TEST(TerrainTools_GroupDropsRowsOfMovedTerrain) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture(WorldKind::Editor);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    const GroupPiece pieces[] = {{IntVec2{0, 0}, 1, 1}, {IntVec2{1, 0}, 1, 1}};
    Guid guids[2];
    Array<PartsValues> whole(TerrainAllocator());
    REQUIRE(NeighborsBuild(world, pieces, 2, 1, guids, whole));
    auto found = TerrainGroupNeighbors::Find(world, guids[0]);
    REQUIRE(found);
    REQUIRE(found.Value().Terrains().Size() == 1);
    CHECK(found.Value().Terrains()[0].terrainGuid == guids[1]);
    CHECK(found.Value().Terrains()[0].keyOffset == IntVec2(1, 0));
    const auto cell = found.Value().FindCell(IntVec2{1, 0});
    REQUIRE(cell.HasValue());
    CHECK(cell->key == IntVec2(0, 0));
    CHECK(cell->component == PartsComponent(world, guids[1], IntVec2{0, 0}));
    CHECK(!found.Value().FindCell(IntVec2{0, 0}).HasValue());
    CHECK(!found.Value().FindCell(IntVec2{1, 1}).HasValue());

    CHECK(!found.Value().KeepsRow(guids[1]));
    CHECK(!found.Value().KeepsRow(Guid{}));
    CHECK(found.Value().KeepsRow(NeighborsUnknown));

    // 이웃이 다른 그룹으로 갔다.
    REQUIRE(GroupSetKey(world, guids[1], GroupKey + 1));
    found = TerrainGroupNeighbors::Find(world, guids[0]);
    REQUIRE(found);
    CHECK(found.Value().InGroup());
    CHECK(found.Value().Terrains().IsEmpty());
    REQUIRE(NeighborsRequest(world, guids[0]));
    CHECK(NeighborsMerge(world, guids[0]) == 0);
    CHECK(GroupRowCount(world, guids[0], IntVec2{0, 0}) == 0);
    CHECK(!GroupMatches(whole, world, guids[0], pieces[0].first));

    CHECK(TerrainGroupNeighbors::Find(world, Guid{}).Error() == ErrorCode::NotFound);
    CHECK(logs.ToolWarnings() == 0 && logs.ToolErrors() == 0);
}

// 이웃의 레벨이 내려가면 저장된 줄로 같은 법선을 얻는다.
TEST(TerrainTools_GroupKeepsRowsOfUnloadedTerrain) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture(WorldKind::Editor);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    auto level = world.CreateLevel("Neighbor");
    REQUIRE(level);
    const Guid all = GroupCreatePiece(world, GroupPiece{IntVec2{0, 0}, 2, 1});
    const Guid stays = GroupCreatePiece(world, GroupPiece{IntVec2{0, 0}, 1, 1});
    const Guid leaves = GroupCreatePiece(world, GroupPiece{IntVec2{1, 0}, 1, 1}, level.Value());
    Array<PartsValues> whole(TerrainAllocator());
    REQUIRE(all != Guid{});
    REQUIRE(stays != Guid{});
    REQUIRE(leaves != Guid{});
    REQUIRE(PartsRead(world, all, whole));
    REQUIRE(GroupSetKey(world, stays, GroupKey));
    REQUIRE(GroupSetKey(world, leaves, GroupKey));
    REQUIRE(NeighborsRequest(world, stays));
    REQUIRE(NeighborsMerge(world, stays) == 1);
    CHECK(GroupMatches(whole, world, stays, IntVec2{0, 0}));

    REQUIRE(world.DestroyLevel(level.Value()));
    REQUIRE(world.Tick(NeighborsTickSeconds));
    REQUIRE(PartsInfo(world, leaves) == nullptr);
    REQUIRE(NeighborsRequest(world, stays));
    CHECK(NeighborsMerge(world, stays) == 0);
    CHECK(GroupRowCount(world, stays, IntVec2{0, 0}) == 1);
    CHECK(GroupMatches(whole, world, stays, IntVec2{0, 0}));

    // 줄을 준 지형을 모르면 두지 않는다.
    REQUIRE(GroupPutRow(world, stays, IntVec2{0, 0}, NeighborsRight, Guid{}, NeighborsRaised));
    REQUIRE(NeighborsRequest(world, stays));
    CHECK(NeighborsMerge(world, stays) == 0);
    CHECK(GroupRowCount(world, stays, IntVec2{0, 0}) == 0);
    CHECK(logs.ToolWarnings() == 0 && logs.ToolErrors() == 0);
}

// 두 지형이 같은 칸에 겹쳐 있고 셋째 지형이 그 옆에 있다. 셋째는 GUID가 작은 쪽만 읽고, 겹친 둘은
// 모두 셋째를 읽는다.
TEST(TerrainTools_GroupOverlapAsksEveryReader) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture(WorldKind::Editor);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    const GroupPiece pieces[] = {
        {IntVec2{0, 0}, 1, 1}, {IntVec2{1, 0}, 1, 1}, {IntVec2{1, 0}, 1, 1}};
    Guid guids[3];
    Array<PartsValues> whole(TerrainAllocator());
    REQUIRE(NeighborsBuild(world, pieces, 2, 1, guids, whole));
    auto found = TerrainGroupNeighbors::Find(world, guids[0]);
    REQUIRE(found);
    const auto cell = found.Value().FindCell(IntVec2{1, 0});
    REQUIRE(cell.HasValue());
    const Guid read = cell->terrainGuid;
    const Guid hidden = read == guids[1] ? guids[2] : guids[1];

    TerrainDiscardChangeSink sink;
    Array<Guid> asked(TerrainAllocator());
    TerrainWorldMergeOptions options;
    options.groupTerrains = &asked;
    const TerrainVertexRect rightEdge{IntVec2{PartsQuads - 1, 2}, IntVec2{PartsQuads - 1, 4}};
    REQUIRE(GroupWriteHeights(world, guids[0], rightEdge, NeighborsRaised, sink));
    CHECK(NeighborsMerge(world, guids[0], options) == 2);
    REQUIRE(asked.Size() == 2);
    CHECK((asked[0] == read && asked[1] == hidden) || (asked[0] == hidden && asked[1] == read));
    CHECK(NeighborsMerge(world, read) == 0);
    CHECK(NeighborsMerge(world, hidden) == 0);

    // 읽히지 않는 지형의 편집은 셋째 지형을 예약하지 않는다. 읽히는 쪽은 예약한다.
    const TerrainVertexRect leftEdge{IntVec2{1, 2}, IntVec2{1, 4}};
    REQUIRE(GroupWriteHeights(world, hidden, leftEdge, NeighborsRaised, sink));
    CHECK(NeighborsMerge(world, hidden) == 0);
    CHECK(!NeighborsPending(world, guids[0]));
    REQUIRE(GroupWriteHeights(world, read, leftEdge, NeighborsRaised, sink));
    CHECK(NeighborsMerge(world, read) == 1);
    CHECK(NeighborsPending(world, guids[0]));
    CHECK(logs.ToolWarnings() == 0 && logs.ToolErrors() == 0);
}

// holdGroups 병합은 저장된 줄로 법선을 구하고, 줄을 바꾸지 않고, 이웃을 예약하지 않는다.
TEST(TerrainTools_GroupHeldMergeLeavesNeighbors) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture(WorldKind::Editor);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    const GroupPiece pieces[] = {{IntVec2{0, 0}, 1, 1}, {IntVec2{1, 0}, 1, 1}};
    Guid guids[2];
    Array<PartsValues> whole(TerrainAllocator());
    REQUIRE(NeighborsBuild(world, pieces, 2, 1, guids, whole));

    // 오른쪽 지형이 멀리 있어도(끄는 중) 왼쪽의 줄과 법선은 그대로다.
    TerrainWorldMergeOptions held;
    held.holdGroups = true;
    REQUIRE(GroupSetRoot(world, guids[1], "relativeTransform.translation.y",
                         GroupComponentLength * 4.0));
    REQUIRE(NeighborsRequest(world, guids[0]));
    CHECK(NeighborsMerge(world, guids[0], held) == 0);
    CHECK(GroupRowCount(world, guids[0], IntVec2{0, 0}) == 1);
    CHECK(GroupMatches(whole, world, guids[0], pieces[0].first));

    // 맞닿은 자리에서 높이가 바뀌어도 예약하지 않는다. 보통 병합은 예약한다.
    REQUIRE(GroupSetRoot(world, guids[1], "relativeTransform.translation.y", 0.0));
    TerrainDiscardChangeSink sink;
    const TerrainVertexRect beside{IntVec2{1, 2}, IntVec2{1, 5}};
    REQUIRE(GroupWriteHeights(world, guids[1], beside, NeighborsRaised, sink));
    CHECK(NeighborsMerge(world, guids[1], held) == 0);
    CHECK(!NeighborsPending(world, guids[0]));
    REQUIRE(NeighborsRequest(world, guids[1]));
    CHECK(NeighborsMerge(world, guids[1]) == 1);
    CHECK(NeighborsPending(world, guids[0]));
    CHECK(logs.ToolWarnings() == 0 && logs.ToolErrors() == 0);
}

} // namespace rocks::test::terrain_group_neighbors_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
