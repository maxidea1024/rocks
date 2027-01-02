// 바뀐 지형에 식생을 다시 붙이고 잇는 시험이다(Docs/Design/Foliage 12.5절, 12.6절, 12.9절 FL4c):
// 높이, 기울기, 구멍, 기울인 지형, 다시 만든 컴포넌트.
#include "FoliageGroundTestSupport.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks::test::foliage_terrain_follow_tests_file {

namespace {

using namespace rocks::test::foliage_ground;

constexpr TerrainHeightsArea WholeGround{IntVec2{0, 0}, IntVec2{TerrainQuads * 2, TerrainQuads}};
constexpr Guid OtherTerrain{0x464f4c5445525241ull, 9};

void FillRaisedGrass(FoliageTypeStaticMesh& type) noexcept {
    FillGrass(type);
    type.zOffset = Interval<float>(3.0f, 4.0f);
}

// 붙이고 끝낸다. 바뀐 것이 있었는지를 준다.
bool Snap(GroundBench& rig, const TerrainHeightsArea& area, bool removesOverHoles = true,
          FoliagePaintTypeSource* types = nullptr) noexcept {
    auto edit = FoliageBaseEdit::Begin(rig.Current(), rig.bench.sink);
    if (!edit) {
        CHECK(edit);
        return false;
    }

    const Array<FoliageRowKey> rows = rig.Rows();
    CHECK(edit.Value().SnapToTerrain({.terrain = TerrainId,
                                      .areas = Span<const TerrainHeightsArea>(&area, 1),
                                      .rows = rows.View(),
                                      .types = types,
                                      .removesOverHoles = removesOverHoles}));
    Array<FoliageKeyChange> changes(FoliageAllocator());
    auto finished = edit.Value().Finish(changes);
    CHECK(finished && changes.IsEmpty());
    return finished && finished.Value();
}

// 지형의 줄이 가리키던 것을 terrain에 잇고 끝낸다.
bool Rebind(GroundBench& rig, const Array<FoliageRowKey>& rows, const Guid& terrain) noexcept {
    Array<FoliageBaseRebind> rebinds(FoliageAllocator());
    for (const FoliageRowKey& row : rows) {
        CHECK(rebinds.TryPushBack(FoliageBaseRebind{row, terrain}));
    }

    auto edit = FoliageBaseEdit::Begin(rig.Current(), rig.bench.sink);
    if (!edit) {
        CHECK(edit);
        return false;
    }

    CHECK(edit.Value().Rebind(rebinds.View()));
    Array<FoliageKeyChange> changes(FoliageAllocator());
    auto finished = edit.Value().Finish(changes);
    CHECK(finished);
    return finished && finished.Value();
}

// 마지막 기록을 되돌린다.
bool UndoLast(GroundBench& rig) noexcept {
    for (const FoliageBaseChange& change : rig.bench.sink.rows.bases) {
        if (!ApplyFoliageBaseChange(rig.Current(), change, true)) {
            return false;
        }
    }

    return Replay(rig.Current(), rig.bench.sink.changes, true) &&
           IsSame(rig.bench.CopyAll(), rig.before);
}

} // namespace

// 올린 땅과 내린 땅을 따라간다. 바뀐 곳 밖은 그대로다. 이미 닿아 있으면 아무것도 바꾸지 않는다.
TEST(FoliageTools_PlantsFollowTheSculptedGround) {
    GroundBench rig(&FillRaisedGrass);
    // 경계의 정점(7)은 그대로라 x가 700보다 작은 땅은 바뀌지 않는다.
    const TerrainHeightsArea right{IntVec2{8, 0}, IntVec2{TerrainQuads * 2, TerrainQuads}};
    rig.Sculpt(right, [](int32, int32) noexcept { return 3 * HeightPerMeter; });
    CHECK(Snap(rig, right) && rig.AreAllOnGround());
    usize raised = 0;
    for (usize index = 0; index < rig.keys.Size(); ++index) {
        const double up = FootOf(rig.Current(), rig.keys[index]).z - rig.feet[index].z;
        const FoliageInstance now = ValueOf(rig.Current(), rig.keys[index]);
        CHECK(rig.feet[index].x < 700.0 ? now == rig.before[index] : up > 0.0);
        CHECK(now.zOffset == rig.before[index].zOffset && now.scale == rig.before[index].scale);
        raised += up > Tolerance ? 1 : 0;
    }

    CHECK(raised > 0 && raised < rig.keys.Size());
    const int32 recorded = rig.bench.sink.recorded;
    CHECK(!Snap(rig, WholeGround) && rig.bench.sink.recorded == recorded);

    rig.Sculpt(right, [](int32 x, int32) noexcept { return -x * 20; });
    CHECK(Snap(rig, right) && rig.AreAllOnGround());
    CHECK(rig.bench.sink.recorded == recorded + 1);
}

// 바뀌었다고 알린 곳만 본다. 되돌리면 처음과 같다.
TEST(FoliageTools_OnlyTheChangedGroundIsSnapped) {
    GroundBench rig;
    rig.Sculpt(WholeGround, [](int32, int32) noexcept { return HeightPerMeter; });
    // 둘레 한 칸까지다: x가 600 이하다.
    const TerrainHeightsArea left{IntVec2{0, 0}, IntVec2{5, TerrainQuads}};
    usize expected = 0;
    for (const Vec3d& foot : rig.feet) {
        expected += foot.x <= 600.0 ? 1 : 0;
    }

    usize raised = 0;
    const bool isChanged = Snap(rig, left);
    for (usize index = 0; index < rig.keys.Size(); ++index) {
        raised += IsNear(FootOf(rig.Current(), rig.keys[index]).z, 100.0) ? 1 : 0;
    }

    CHECK(raised == expected && isChanged == (expected > 0));
    CHECK(Snap(rig, WholeGround) && rig.AreAllOnGround());
}

// 법선에 맞춘 식생은 새 기울기에 다시 맞춘다. 종류를 모르면 자리만 옮긴다.
TEST(FoliageTools_AlignedPlantsTiltWithTheGround) {
    GroundBench rig;
    REQUIRE((rig.before[0].flags & FoliageInstance::AlignToNormal) != 0);
    // x가 1 m 늘 때 1 m 오른다.
    const auto slope = [](int32 x, int32) noexcept { return x * HeightPerMeter; };
    rig.Sculpt(WholeGround, slope);
    CHECK(Snap(rig, WholeGround) && rig.AreAllOnGround());
    for (usize index = 0; index < rig.keys.Size(); ++index) {
        CHECK(ValueOf(rig.Current(), rig.keys[index]).rotation == rig.before[index].rotation);
    }

    CHECK(UndoLast(rig));
    OneTypeSource types(*rig.bench.grass);
    CHECK(Snap(rig, WholeGround, true, &types) && types.asked == 1 && rig.AreAllOnGround());
    const double half = math::Sqrt(0.5);
    for (usize index = 0; index < rig.keys.Size(); ++index) {
        const FoliageInstance now = ValueOf(rig.Current(), rig.keys[index]);
        const Vec3d up = Quatd(now.rotation).GetUpVector();
        CHECK((up - Vec3d(-half, 0.0, half)).Length() < 1.0e-3);
        CHECK(now.preAlignRotation == rig.before[index].preAlignRotation);
    }

    // 평평해지면 처음의 회전으로 돌아온다.
    rig.Sculpt(WholeGround, [](int32, int32) noexcept { return 0; });
    CHECK(Snap(rig, WholeGround, true, &types));
    for (usize index = 0; index < rig.keys.Size(); ++index) {
        const Quatd now(ValueOf(rig.Current(), rig.keys[index]).rotation);
        const Quatd was(rig.before[index].rotation);
        CHECK((now.GetUpVector() - was.GetUpVector()).Length() < 1.0e-3);
        CHECK((now.RotateVector(Vec3d(1.0, 0.0, 0.0)) - was.RotateVector(Vec3d(1.0, 0.0, 0.0)))
                  .Length() < 1.0e-3);
    }
}

// 구멍 위의 식생만 지운다. 지우지 말라고 하면 모두 남는다.
TEST(FoliageTools_HolesTakeTheirPlants) {
    GroundBench rig;
    const TerrainHeightsArea quads{IntVec2{7, 0}, IntVec2{8, TerrainQuads}};
    rig.Dig(quads);
    usize expected = 0;
    for (const Vec3d& foot : rig.feet) {
        expected += foot.x < 700.0 ? 1 : 0;
    }

    REQUIRE(expected > 0 && expected < rig.keys.Size());
    CHECK(!Snap(rig, quads, false) && IsSame(rig.bench.CopyAll(), rig.before));
    CHECK(Snap(rig, quads) && rig.bench.CountAll() == expected);
    CHECK(UndoLast(rig));
}

// 기울인 지형에서는 지형의 위쪽 축을 따라 옮긴다.
TEST(FoliageTools_PlantsFollowATiltedTerrain) {
    GroundBench rig(&FillRaisedGrass, Turned(Vec3d(1.0, 0.0, 0.0), 0.3));
    REQUIRE(rig.AreAllOnGround());
    rig.Sculpt(WholeGround, [](int32 x, int32 y) noexcept { return (x + y) * 40; });
    CHECK(!rig.AreAllOnGround() && Snap(rig, WholeGround) && rig.AreAllOnGround());
}

// 다시 만든 컴포넌트에 이어도 식생은 움직이지 않는다. 없어진 칸의 식생은 지운다.
TEST(FoliageTools_PlantsAreBoundToRemadeTerrain) {
    GroundBench rig;
    const usize left = [&]() noexcept {
        usize count = 0;
        for (const Vec3d& foot : rig.feet) {
            count += foot.x < 700.0 ? 1 : 0;
        }

        return count;
    }();
    const Array<FoliageRowKey> old = RowsOf(rig.Current(), rig.cells[1]);
    REQUIRE(old.Size() == 1 && left > 0 && left < rig.keys.Size());
    rig.DropCell(1);
    rig.cells[1] = AddTerrainCell(rig.Current(), rig.terrain, 1, true);
    REQUIRE(!rig.cells[1].IsNull());
    CHECK(Rebind(rig, old, TerrainId) || !RowsOf(rig.Current(), rig.cells[1]).IsEmpty());
    const Array<FoliageRowKey> now = RowsOf(rig.Current(), rig.cells[1]);
    REQUIRE(now.Size() == 1);
    CHECK(rig.bench.CountAll() == rig.keys.Size());
    for (usize index = 0; index < rig.keys.Size(); ++index) {
        const FoliageInstance value = ValueOf(rig.Current(), rig.keys[index]);
        CHECK(value.position == rig.before[index].position);
        CHECK(rig.feet[index].x < 700.0 || value.base == now[0].row);
    }

    // 이은 식생은 새 컴포넌트의 땅을 따라간다.
    rig.Sculpt(WholeGround, [](int32, int32) noexcept { return HeightPerMeter; });
    CHECK(Snap(rig, WholeGround) && rig.AreAllOnGround());

    rig.DropCell(1);
    CHECK(Rebind(rig, now, TerrainId) && rig.bench.CountAll() == left);
    bool isEmpty = false;
    (void)StoredPlace(rig.Current(), now[0], &isEmpty);
    CHECK(isEmpty);

    // 지형이 없으면 모두 지운다.
    const Array<FoliageRowKey> rest = RowsOf(rig.Current(), rig.cells[0]);
    CHECK(Rebind(rig, rest, OtherTerrain) && rig.bench.CountAll() == 0);
}

} // namespace rocks::test::foliage_terrain_follow_tests_file
#endif
