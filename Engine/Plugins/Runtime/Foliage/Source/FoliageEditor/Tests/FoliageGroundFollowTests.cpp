// 식생이 지형을 따라가는 시험이다(Docs/Design/Foliage 12.5절, 12.6절, 12.9절 FL4c): 되돌리기 하나,
// 기록 없는 변경, 옮기면서 조각하기, 다시 만든 컴포넌트, 바뀐 지형, 끄기.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "../../FoliageTools/Tests/FoliageGroundTestSupport.h"
#include "FoliageFollowTestSupport.h"
#include "FoliageToolTestSupport.h"

#include <EditorBackend/WorldEditing/StructuralEdits.h>
#include <Terrain/Actors/TerrainRegion.generated.h>
#include <Terrain/World/TerrainHeightsChange.h>
#include <Terrain/World/TerrainReplacement.h>

namespace rocks::test::foliage_ground_follow_tests_file {

namespace {

using namespace rocks::test::foliage_follow;
using namespace rocks::test::foliage_ground;

constexpr TerrainHeightsArea WholeGround{IntVec2{0, 0}, IntVec2{TerrainQuads * 2, TerrainQuads}};
constexpr Guid NewTerrain{0x464f4c5445525241ull, 2};

void Announce(GroundBench& ground, TerrainHeightsChangeKind kind) noexcept {
    ground.Terrains().OnHeightsChanged().Broadcast(
        TerrainHeightsChange{TerrainId, kind, Span<const TerrainHeightsArea>(&WholeGround, 1)});
}

// 땅 전체를 meters로 만들고 kind로 알린다. Edited면 되돌리기 하나를 쓴다.
void Raise(GroundBench& ground, FollowRig& rig, int32 meters,
           TerrainHeightsChangeKind kind) noexcept {
    const auto sculpt = [&]() noexcept {
        ground.Sculpt(WholeGround,
                      [meters](int32, int32) noexcept { return meters * HeightPerMeter; });
        Announce(ground, kind);
    };
    if (kind != TerrainHeightsChangeKind::Edited) {
        sculpt();
        return;
    }

    editor::TransactionScope scope(rig.History(), "Sculpt");
    sculpt();
}

ObjectHandle RootOf(World& world, ObjectHandle actor) noexcept {
    ObjectHandle root;
    CHECK(world.With<Actor>(
        actor, [&root](const Actor& value) noexcept { root = value.RootComponent(); }));
    return root;
}

} // namespace

// 조각한 것과 같은 되돌리기에 들어간다. 되돌릴 때 오는 알림에는 다시 붙이지 않는다. 땅 위의 판에
// 놓은 식생은 그대로다.
TEST(FoliageEditor_PlantsFollowTheSculptedTerrain) {
    GroundBench ground;
    const ObjectHandle plate = ground.bench.surface.AddPlate(40.0, 300.0, 100.0);
    REQUIRE(ground.bench.surface.rig.Tick());
    // 붓의 구를 판의 높이에 둔다. 땅에 두면 가장자리에서는 구가 판에 닿지 않아 땅에 놓는다.
    FoliageBrush brush = StrokeBench::BrushAt(300.0, 0.0);
    brush.center.z = 40.0;
    FoliageStroke stroke = ground.bench.Begin();
    const auto painted = stroke.Paint(*ground.bench.grass, brush);
    REQUIRE(painted && stroke.Finish());
    const usize onPlate = painted.Value().added;
    REQUIRE(onPlate > 0 && !RowsOf(ground.Current(), plate).IsEmpty());
    FollowRig rig(ground.bench, plate);
    Raise(ground, rig, 2, TerrainHeightsChangeKind::Edited);
    CHECK(rig.History().UndoCount() == 1);
    usize raised = 0;
    usize still = 0;
    for (usize index = 0; index < rig.keys.Size(); ++index) {
        const double up = FootOf(rig.Current(), rig.keys[index]).z - rig.feet[index].z;
        raised += IsNear(up, 200.0) ? 1 : 0;
        still += IsNear(up, 0.0) ? 1 : 0;
    }

    CHECK(raised == ground.keys.Size() && still == onPlate);

    CHECK(rig.rig.Undo());
    Raise(ground, rig, 0, TerrainHeightsChangeKind::Restored);
    rig.follower.Tick();
    CHECK(rig.IsUntouched() && rig.History().UndoCount() == 0);
    CHECK(rig.rig.Redo() && !rig.IsUntouched());
}

// 기록 없이 바뀐 땅은 다음 Tick에 기록 없이 따라간다. 되돌리기가 식생을 옛 높이로 돌려놓으면 다시
// 붙인다.
TEST(FoliageEditor_PlantsFollowUnrecordedGround) {
    GroundBench ground;
    FollowRig rig(ground.bench, ground.cells[0]);
    Raise(ground, rig, 1, TerrainHeightsChangeKind::Edited);
    CHECK(ground.AreAllOnGround() && rig.History().UndoCount() == 1);

    Raise(ground, rig, 3, TerrainHeightsChangeKind::Unrecorded);
    CHECK(!ground.AreAllOnGround());
    {
        // 열린 Transaction이 있으면 기다린다.
        editor::TransactionScope scope(rig.History(), "Busy");
        rig.follower.Tick();
        CHECK(!ground.AreAllOnGround());
    }

    rig.follower.Tick();
    CHECK(ground.AreAllOnGround() && rig.History().UndoCount() == 1);
    const Array<FoliageInstance> settled = ground.bench.CopyAll();
    rig.follower.Tick();
    CHECK(IsSame(ground.bench.CopyAll(), settled));

    CHECK(rig.rig.Undo() && !ground.AreAllOnGround());
    rig.follower.Tick();
    CHECK(ground.AreAllOnGround() && IsSame(ground.bench.CopyAll(), settled));
    CHECK(rig.History().UndoCount() == 0 && rig.rig.Redo());
    rig.follower.Tick();
    CHECK(ground.AreAllOnGround());
}

// 구멍을 뚫으면 식생이 없어지고 되돌리면 돌아온다. 기록 없는 구멍은 식생을 지우지 않는다.
TEST(FoliageEditor_HolesTakeTheirPlantsInOneUndo) {
    GroundBench ground;
    FollowRig rig(ground.bench, ground.cells[0]);
    ground.Dig(WholeGround);
    Announce(ground, TerrainHeightsChangeKind::Unrecorded);
    rig.follower.Tick();
    CHECK(rig.IsUntouched());
    {
        editor::TransactionScope scope(rig.History(), "Dig");
        Announce(ground, TerrainHeightsChangeKind::Edited);
    }

    CHECK(ground.bench.CountAll() == 0 && rig.History().UndoCount() == 1);
    CHECK(rig.rig.Undo() && rig.IsUntouched());
}

// 법선에 맞춘 식생은 편집하는 타입의 규칙으로 다시 기울인다. 둘레의 법선을 섞는 타입도 같다.
TEST(FoliageEditor_AlignedPlantsUseTheEditedType) {
    GroundBench ground;
    foliage_tools_support::EditedTypes types(ground.bench);
    types.Add(GrassType, [](FoliageTypeStaticMesh& type) noexcept {
        FillGrass(type);
        type.averageNormal = true;
        type.alignMaxAngle = 30.0f;
    });
    FollowRig rig(ground.bench, ground.cells[0]);
    rig.types = &types;
    {
        editor::TransactionScope scope(rig.History(), "Slope");
        // 45도 비탈이다. 타입은 30도까지만 눕힌다.
        ground.Sculpt(WholeGround, [](int32 x, int32) noexcept { return x * HeightPerMeter; });
        Announce(ground, TerrainHeightsChangeKind::Edited);
    }

    CHECK(ground.AreAllOnGround());
    for (const FoliageInstanceKey& key : rig.keys) {
        const Vec3d up = Quatd(ValueOf(rig.Current(), key).rotation).GetUpVector();
        CHECK((up - Vec3d(-0.5, 0.0, math::Sqrt(0.75))).Length() < 1.0e-3);
    }

    CHECK(rig.rig.Undo() && rig.IsUntouched());
}

// 지형을 옮기면서 조각하면 옮긴 자리의 새 높이에 선다.
TEST(FoliageEditor_MovedAndSculptedTerrain) {
    GroundBench ground;
    FollowRig rig(ground.bench, ground.cells[0]);
    const Vec3d step(50.0, 20.0, 30.0);
    {
        editor::TransactionScope scope(rig.History(), "Move And Sculpt");
        rig.Shift(RootOf(rig.Current(), ground.terrain), step);
        ground.Sculpt(WholeGround, [](int32, int32) noexcept { return HeightPerMeter; });
        Announce(ground, TerrainHeightsChangeKind::Edited);
    }

    CHECK(ground.bench.surface.rig.Tick() && rig.HasMoved(step + Vec3d(0.0, 0.0, 100.0)));
    CHECK(rig.rig.Undo() && rig.IsUntouched());
    rig.followsTerrain = false;
    Raise(ground, rig, 2, TerrainHeightsChangeKind::Edited);
    Raise(ground, rig, 2, TerrainHeightsChangeKind::Unrecorded);
    rig.follower.Tick();
    CHECK(rig.IsUntouched());
}

// 컴포넌트를 다시 만들어도 식생은 제자리에 남아 새 컴포넌트를 따라간다. 칸을 지우면 없어진다.
TEST(FoliageEditor_PlantsStayOnRemadeTerrain) {
    GroundBench ground;
    FollowRig rig(ground.bench, ground.cells[1]);
    const auto drop = [&]() noexcept {
        const TerrainInfo* const info = ground.Terrains().FindInfo(TerrainId);
        const ObjectHandle both[] = {info->FindComponent(IntVec2{1, 0}), ground.cells[1]};
        CHECK(editor::DestroyComponentsRecorded(rig.History(), rig.Current(),
                                                Span<const ObjectHandle>(both)));
    };
    {
        editor::TransactionScope scope(rig.History(), "Remake");
        drop();
        ground.cells[1] = AddTerrainCell(rig.Current(), ground.terrain, 1, true);
        REQUIRE(!ground.cells[1].IsNull());
    }

    CHECK(ground.bench.CountAll() == rig.keys.Size() && rig.HasMoved(Vec3d::Zero()));
    CHECK(RowsOf(rig.Current(), ground.cells[1]).Size() == 1);
    rig.ShiftOnce(RootOf(rig.Current(), ground.terrain), Vec3d(0.0, 0.0, 25.0));
    CHECK(rig.HasMoved(Vec3d(0.0, 0.0, 25.0)));

    usize left = 0;
    for (const Vec3d& foot : rig.feet) {
        left += foot.x < 700.0 ? 1 : 0;
    }

    {
        editor::TransactionScope scope(rig.History(), "Delete Cell");
        drop();
    }

    CHECK(ground.bench.CountAll() == left);
}

// region의 크기를 바꾸면 칸을 같은 지형의 다른 Actor에 다시 만든다. 식생은 새 칸으로 이어지고,
// region이 지형과 함께 움직이면 두 Actor의 식생이 모두 따라간다.
TEST(FoliageEditor_PlantsFollowTheTerrainRegions) {
    GroundBench ground;
    FollowRig rig(ground.bench, ground.cells[0]);
    ObjectHandle region;
    {
        editor::TransactionScope scope(rig.History(), "Regions");
        const TerrainInfo* const info = ground.Terrains().FindInfo(TerrainId);
        const ObjectHandle both[] = {info->FindComponent(IntVec2{1, 0}), ground.cells[1]};
        CHECK(editor::DestroyComponentsRecorded(rig.History(), rig.Current(),
                                                Span<const ObjectHandle>(both)));
        region = SpawnEmptyTerrain<TerrainRegion>(rig.Current());
        REQUIRE(!region.IsNull());
        ground.cells[1] = AddTerrainCell(rig.Current(), region, 1, true);
        REQUIRE(!ground.cells[1].IsNull());
    }

    CHECK(rig.HasMoved(Vec3d::Zero()) && RowsOf(rig.Current(), ground.cells[1]).Size() == 1);
    const Vec3d step(30.0, 0.0, 45.0);
    {
        editor::TransactionScope scope(rig.History(), "Move Regions");
        rig.Shift(RootOf(rig.Current(), ground.terrain), step);
        rig.Shift(RootOf(rig.Current(), region), step);
    }

    CHECK(ground.bench.surface.rig.Tick() && rig.HasMoved(step));
    CHECK(rig.rig.Undo() && rig.HasMoved(Vec3d::Zero()));
}

// 크기를 바꾼 지형에는 그대로 이어지고, 지우기만 한 지형의 식생은 없어진다.
TEST(FoliageEditor_PlantsMoveToTheResizedTerrain) {
    GroundBench ground;
    FollowRig rig(ground.bench, ground.cells[0]);
    ObjectHandle made[2];
    {
        editor::TransactionScope scope(rig.History(), "Resize");
        const ObjectHandle actor = SpawnEmptyTerrain(rig.Current(), NewTerrain);
        REQUIRE(!actor.IsNull());
        for (int32 column = 0; column < 2; ++column) {
            made[column] = AddTerrainCell(rig.Current(), actor, column, true);
            REQUIRE(!made[column].IsNull());
        }

        CHECK(editor::DestroyActorsRecorded(rig.History(), rig.Current(),
                                            Span<const ObjectHandle>(&ground.terrain, 1)));
        ground.Terrains().OnTerrainReplaced().Broadcast(TerrainReplacement{TerrainId, NewTerrain});
        ground.terrain = actor;
    }

    CHECK(rig.HasMoved(Vec3d::Zero()));
    CHECK(RowsOf(rig.Current(), made[0]).Size() == 1 && RowsOf(rig.Current(), made[1]).Size() == 1);
    const Array<FoliageInstance> bound = ground.bench.CopyAll();
    {
        editor::TransactionScope scope(rig.History(), "Delete");
        CHECK(editor::DestroyActorsRecorded(rig.History(), rig.Current(),
                                            Span<const ObjectHandle>(&ground.terrain, 1)));
    }

    CHECK(ground.bench.CountAll() == 0);
    CHECK(rig.rig.Undo() && IsSame(ground.bench.CopyAll(), bound));
}

// 지운 지형이 Transaction을 닫을 때까지 정리되지 않아도 같다. 정리가 실패하면 그렇게 된다.
TEST(FoliageEditor_PlantsLeaveATerrainThatIsStillThere) {
    const bool cases[] = {true, false};
    for (const bool isReplaced : cases) {
        GroundBench ground;
        FollowRig rig(ground.bench, ground.cells[0]);
        World& world = rig.Current();
        ObjectHandle made[2];
        {
            editor::TransactionScope scope(rig.History(), "Resize");
            // 이 Transaction이 지형을 건드린 것으로 적는다.
            rig.Shift(RootOf(world, ground.terrain), Vec3d::Zero());
            const ObjectHandle actor = SpawnEmptyTerrain(world, NewTerrain);
            REQUIRE(!actor.IsNull());
            for (int32 column = 0; column < 2; ++column) {
                made[column] = AddTerrainCell(world, actor, column, true);
                REQUIRE(!made[column].IsNull());
            }

            REQUIRE(world.DestroyActor(ground.terrain));
            if (isReplaced) {
                ground.Terrains().OnTerrainReplaced().Broadcast(
                    TerrainReplacement{TerrainId, NewTerrain});
            }

            CHECK(world.IsPendingDestroy(ground.terrain) &&
                  ground.Terrains().FindInfo(TerrainId) != nullptr);
        }

        if (isReplaced) {
            CHECK(rig.HasMoved(Vec3d::Zero()));
            CHECK(RowsOf(world, made[0]).Size() == 1 && RowsOf(world, made[1]).Size() == 1);
        } else {
            CHECK(ground.bench.CountAll() == 0);
        }
    }
}

} // namespace rocks::test::foliage_ground_follow_tests_file
#endif
