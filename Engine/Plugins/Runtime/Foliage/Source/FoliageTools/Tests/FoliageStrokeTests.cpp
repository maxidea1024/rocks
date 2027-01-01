// 획의 시험이다(Docs/Design/Foliage 9.7절, 9.11절 FL2c): 칠하기, 하나씩 놓기, 지우기, 기록, 취소.
#include "FoliageStrokeTestSupport.h"
#include "FoliageTerrainTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Core/Math/RandomStream.h>
#include <FoliageTools/Stroke/FoliageBlockChange.h>

namespace rocks::test::foliage_stroke_tests_file {

namespace {

using namespace rocks::test::foliage_stroke;
using namespace rocks::test::foliage_terrain;

constexpr float Spacing = 20.0f;

void FillSpacedGrass(FoliageTypeStaticMesh& type) noexcept {
    type.density = GrassDensity * 5.0f;
    type.radius = Spacing;
}

void FillLayeredGrass(FoliageTypeStaticMesh& type) noexcept {
    type.density = 8000.0f;
    CHECK(type.terrainLayers.TryEmplaceBack(type.terrainLayers.GetAllocator()));
    CHECK(type.terrainLayers[0].TryAssign(GrassLayer, StringView()));
}

} // namespace

// 겹쳐 찍어도 붓 안의 수가 밀도를 넘지 않는다. 원점은 칸 넷이 만나는 곳이다.
TEST(FoliageTools_StrokePaintsUpToTheDensity) {
    StrokeBench bench;
    (void)bench.surface.AddPlate(0.0);
    FoliageStroke stroke = bench.Begin();
    auto first = stroke.Paint(*bench.grass, StrokeBench::BrushAt(0.0, 0.0));
    REQUIRE(first);
    CHECK(first.Value().added == BrushCount && !first.Value().isTruncated);
    CHECK(bench.sink.spawned == 4);
    auto again = stroke.Paint(*bench.grass, StrokeBench::BrushAt(0.0, 0.0));
    CHECK(again && again.Value().added == 0);
    for (int32 step = 1; step <= 3; ++step) {
        const double x = step * 30.0;
        REQUIRE(stroke.Paint(*bench.grass, StrokeBench::BrushAt(x, 0.0)));
        CHECK(bench.Find(Vec3d(x, 0.0, 0.0), BrushRadius).Size() == BrushCount);
    }

    auto finished = stroke.Finish();
    CHECK(finished && finished.Value() && bench.sink.recorded == 1 && bench.sink.spawned == 4);
    CHECK(stroke.Paint(*bench.grass, StrokeBench::BrushAt(0.0, 0.0)).Error() ==
          ErrorCode::WrongContext);

    // 놓은 것은 땅 위에 있고 제 칸에 든다.
    for (const FoliageFoundInstance& found : bench.Find(Vec3d::Zero(), 1000.0)) {
        CHECK(IsNear(found.position.z, 0.0));
        CHECK(bench.Current().With<FoliageCellComponent>(
            found.key.cell, [&](const FoliageCellComponent& cell) noexcept {
                const Vec3d center = cell.WorldTransformOrComponents().translation;
                CHECK((center.x > 0.0) == (found.position.x >= 0.0));
                CHECK((center.y > 0.0) == (found.position.y >= 0.0));
                CHECK(cell.Bases().Size() == 1);
            }));
    }
}

TEST(FoliageTools_StrokeFollowsPressureAndLimits) {
    StrokeBench bench;
    (void)bench.surface.AddPlate(0.0);
    FoliageStroke stroke = bench.Begin();
    auto half = stroke.Paint(*bench.grass, StrokeBench::BrushAt(0.0, 0.0, 0.5f));
    CHECK(half && half.Value().added == 16);
    auto none = stroke.Paint(*bench.grass, StrokeBench::BrushAt(0.0, 0.0, 0.0f));
    CHECK(none && none.Value().added == 0);

    FoliageBrush broken = StrokeBench::BrushAt(0.0, 0.0);
    broken.radius = 0.0;
    CHECK(stroke.Paint(*bench.grass, broken).Error() == ErrorCode::InvalidArgument);
    CHECK(stroke.Erase(*bench.grass, broken).Error() == ErrorCode::InvalidArgument);
    FoliagePaintSettings settings;
    settings.gridSize = 1;
    CHECK(FoliageStroke::Begin(bench.Current(), bench.sink, bench.search, Move(settings), 1)
              .Error() == ErrorCode::InvalidArgument);

    // 붓이 아주 크면 뽑는 수를 자르고 알린다. 판은 붓보다 훨씬 작다.
    FoliageBrush huge = StrokeBench::BrushAt(0.0, 0.0);
    huge.radius = 6000.0;
    auto cut = stroke.Paint(*bench.grass, huge);
    CHECK(cut && cut.Value().isTruncated && cut.Value().added > 0);
}

// 칸의 경계를 넘어서도, 여러 번 찍어도 둘 사이가 radius보다 멀다.
TEST(FoliageTools_StrokeKeepsTheSpacing) {
    StrokeBench bench(&FillSpacedGrass);
    (void)bench.surface.AddPlate(0.0);
    FoliageStroke stroke = bench.Begin();
    for (const double x : {0.0, 0.0, 50.0, -50.0}) {
        REQUIRE(stroke.Paint(*bench.grass, StrokeBench::BrushAt(x, 0.0)));
    }

    const Array<FoliageFoundInstance> all = bench.Find(Vec3d::Zero(), 1000.0);
    CHECK(all.Size() > 20);
    for (usize left = 0; left < all.Size(); ++left) {
        for (usize right = left + 1; right < all.Size(); ++right) {
            CHECK((all[left].position - all[right].position).Length() >
                  static_cast<double>(Spacing));
        }
    }
}

TEST(FoliageTools_StrokePlacesOne) {
    StrokeBench bench(&FillSpacedGrass);
    (void)bench.surface.AddPlate(0.0);
    FoliageStroke stroke = bench.Begin();
    FoliageBrush brush = StrokeBench::BrushAt(30.0, 40.0, 0.0f);
    auto placed = stroke.PlaceOne(*bench.grass, brush);
    REQUIRE(placed && placed.Value().added == 1);
    const Array<FoliageFoundInstance> all = bench.Find(Vec3d::Zero(), 1000.0);
    REQUIRE(all.Size() == 1);
    CHECK((all[0].position - brush.center).Length() < Tolerance);
    // 너무 가깝다.
    brush.center.x += 10.0;
    placed = stroke.PlaceOne(*bench.grass, brush);
    CHECK(placed && placed.Value().added == 0);
    brush.center.x += 20.0;
    placed = stroke.PlaceOne(*bench.grass, brush);
    CHECK(placed && placed.Value().added == 1);
    // 면에서 떨어져 있다.
    brush.center = Vec3d(-50.0, 0.0, 5.0);
    placed = stroke.PlaceOne(*bench.grass, brush);
    CHECK(placed && placed.Value().added == 0);
}

TEST(FoliageTools_StrokeErasesDownToTheDensity) {
    StrokeBench bench;
    (void)bench.surface.AddPlate(0.0);
    REQUIRE(bench.PaintOnce(0.0, 0.0) == BrushCount);
    FoliagePaintSettings half;
    half.eraseDensity = 0.5f;
    FoliageStroke thinning = bench.Begin(Move(half));
    auto erased = thinning.Erase(*bench.grass, StrokeBench::BrushAt(0.0, 0.0));
    CHECK(erased && erased.Value().removed == 15 && bench.CountAll() == 16);
    erased = thinning.Erase(*bench.grass, StrokeBench::BrushAt(0.0, 0.0));
    CHECK(erased && erased.Value().removed == 0);
    CHECK(thinning.Finish());
    REQUIRE(bench.sink.changes.Size() > 0);
    for (const FoliageBlockChange& change : bench.sink.changes) {
        CHECK(!change.before.IsEmpty() && change.after.IsEmpty());
    }

    // 판은 절차 메시다. 메시를 끄면 그 위의 것은 지우지 않는다.
    FoliagePaintSettings filtered;
    filtered.filter.staticMeshes = false;
    FoliageStroke guarded = bench.Begin(Move(filtered));
    erased = guarded.Erase(*bench.grass, StrokeBench::BrushAt(0.0, 0.0));
    CHECK(erased && erased.Value().removed == 0);
    auto unchanged = guarded.Finish();
    CHECK(unchanged && !unchanged.Value() && bench.sink.recorded == 2);

    FoliageStroke clearing = bench.Begin();
    erased = clearing.Erase(*bench.grass, StrokeBench::BrushAt(0.0, 0.0, 0.5f));
    CHECK(erased && erased.Value().removed == 8);
    erased = clearing.Erase(*bench.grass, StrokeBench::BrushAt(0.0, 0.0));
    CHECK(erased && erased.Value().removed == 8 && bench.CountAll() == 0);
}

// 기록을 되돌리고 다시 하면 처음과 끝이 bit까지 같다. 같은 방향을 두 번 해도 같다.
TEST(FoliageTools_StrokeRecordsWhatItChanged) {
    StrokeBench bench;
    (void)bench.surface.AddPlate(0.0);
    (void)bench.PaintOnce(0.0, 0.0);
    const Array<FoliageInstance> before = bench.CopyAll();
    FoliageStroke stroke = bench.Begin({}, 11);
    REQUIRE(stroke.Erase(*bench.grass, StrokeBench::BrushAt(60.0, 0.0)));
    REQUIRE(stroke.Paint(*bench.grass, StrokeBench::BrushAt(30.0, 0.0)));
    // 방금 칠한 것 가운데 몇을 다시 지운다.
    REQUIRE(stroke.Erase(*bench.grass, StrokeBench::BrushAt(120.0, 0.0)));
    REQUIRE(stroke.Finish());
    const Array<FoliageInstance> after = bench.CopyAll();
    CHECK(!IsSame(before, after));
    for (const bool toBefore : {true, true, false, false, true, false}) {
        for (const FoliageBlockChange& change : bench.sink.changes) {
            CHECK(ApplyFoliageChange(bench.Current(), change, toBefore));
        }

        CHECK(IsSame(bench.CopyAll(), toBefore ? before : after));
    }

    FoliageBlockChange gone;
    CHECK(!ApplyFoliageChange(bench.Current(), gone, true));
}

TEST(FoliageTools_StrokeCancelPutsEverythingBack) {
    StrokeBench bench;
    (void)bench.surface.AddPlate(0.0);
    {
        // 끝내지 않고 없앤다. 만든 칸도 사라진다.
        FoliageStroke dropped = bench.Begin();
        REQUIRE(dropped.Paint(*bench.grass, StrokeBench::BrushAt(0.0, 0.0)));
        CHECK(bench.CountCells() == 4);
    }

    CHECK(bench.CountCells() == 0 && bench.sink.recorded == 0);
    (void)bench.PaintOnce(0.0, 0.0);
    const Array<FoliageInstance> before = bench.CopyAll();
    const auto change = [&](FoliageStroke& stroke) noexcept {
        CHECK(stroke.Erase(*bench.grass, StrokeBench::BrushAt(60.0, 0.0)));
        CHECK(stroke.Paint(*bench.grass, StrokeBench::BrushAt(-60.0, 0.0)));
        CHECK(!IsSame(bench.CopyAll(), before));
    };
    FoliageStroke cancelled = bench.Begin({}, 21);
    change(cancelled);
    cancelled.Cancel();
    cancelled.Cancel();
    CHECK(IsSame(bench.CopyAll(), before));

    // 기록을 만들지 못했다.
    FoliageStroke unrecorded = bench.Begin({}, 22);
    change(unrecorded);
    bench.sink.canPrepare = false;
    CHECK(unrecorded.Finish().Error() == ErrorCode::OutOfMemory);
    bench.sink.canPrepare = true;
    CHECK(IsSame(bench.CopyAll(), before));

    // 획 도중에 Transaction이 바뀌었다.
    FoliageStroke interrupted = bench.Begin({}, 23);
    change(interrupted);
    bench.sink.isOpen = false;
    CHECK(interrupted.Paint(*bench.grass, StrokeBench::BrushAt(0.0, 0.0)).Error() ==
          ErrorCode::Cancelled);
    bench.sink.isOpen = true;
    CHECK(IsSame(bench.CopyAll(), before));
    CHECK(interrupted.Finish().Error() == ErrorCode::WrongContext && bench.sink.recorded == 1);
}

TEST(FoliageTools_StrokeRespectsReadOnlyLevels) {
    StrokeBench bench;
    (void)bench.surface.AddPlate(0.0);
    (void)bench.PaintOnce(0.0, 0.0);
    bench.sink.canEdit = false;
    FoliageStroke stroke = bench.Begin();
    auto erased = stroke.Erase(*bench.grass, StrokeBench::BrushAt(0.0, 0.0));
    CHECK(erased && erased.Value().removed == 0 && erased.Value().refusedByLevel == BrushCount);
    auto painted = stroke.Paint(*bench.grass, StrokeBench::BrushAt(-100.0, 0.0));
    CHECK(painted && painted.Value().added == 0 && painted.Value().refusedByLevel > 0);
    CHECK(bench.CountAll() == BrushCount);
}

// 옮긴 칸은 새 식생을 받지 않지만, 거기 놓인 것은 센다.
TEST(FoliageTools_StrokeCountsMovedCells) {
    StrokeBench bench;
    (void)bench.surface.AddPlate(0.0);
    // x = 0, 10, …, 100의 열하나가 붓 안이다.
    const ObjectHandle moved = bench.surface.rig.AddCell(IntVec2(0, 0));
    (void)bench.surface.rig.AddPlants(moved, GrassType, 40);
    FoliageStroke stroke = bench.Begin();
    auto painted = stroke.Paint(*bench.grass, StrokeBench::BrushAt(0.0, 0.0));
    CHECK(painted && painted.Value().added == BrushCount - 11);
    CHECK(bench.Find(Vec3d::Zero(), BrushRadius).Size() == BrushCount);
    CHECK(stroke.Finish());
    for (const FoliageBlockChange& change : bench.sink.changes) {
        CHECK(change.cell != moved);
    }
}

// 가중치 0.5인 곳은 다섯째 묶음이라 후보의 60%만 놓는다. 후보도 절반쯤만 난수를 지난다.
TEST(FoliageTools_StrokeThinsOutLightlyPaintedLayers) {
    StrokeBench bench(&FillLayeredGrass);
    REQUIRE(!SpawnTerrain(bench.Current(), true, 128).IsNull());
    FoliageBrush brush = StrokeBench::BrushAt(450.0, 450.0);
    brush.radius = 200.0;
    FoliageStroke stroke = bench.Begin();
    auto painted = stroke.Paint(*bench.grass, brush);
    REQUIRE(painted);
    // 1005 × 0.5 × 0.6이다.
    CHECK(painted.Value().added > 240 && painted.Value().added < 360);
    const usize first = painted.Value().added;
    painted = stroke.Paint(*bench.grass, brush);
    // 있는 것도 같은 묶음에 세므로 (후보 − 있는 수) × 0.6이다.
    CHECK(painted && painted.Value().added > 60 && painted.Value().added < first);
}

TEST(FoliageTools_StrokeFillsFullyPaintedLayers) {
    StrokeBench bench(&FillLayeredGrass);
    REQUIRE(!SpawnTerrain(bench.Current(), true, 255).IsNull());
    FoliageBrush brush = StrokeBench::BrushAt(350.0, 350.0);
    brush.radius = 200.0;
    FoliageStroke stroke = bench.Begin();
    auto painted = stroke.Paint(*bench.grass, brush);
    CHECK(painted && painted.Value().added == 1005);
}

// 지운 칸은 World가 정리하기 전에도 목록과 검색에 없다.
TEST(FoliageTools_DestroyedCellsAreGoneAtOnce) {
    StrokeBench bench;
    (void)bench.surface.AddPlate(0.0);
    REQUIRE(bench.PaintOnce(0.0, 0.0) == BrushCount && bench.CountCells() == 4);
    const Array<FoliageFoundInstance> all = bench.Find(Vec3d::Zero(), 100000.0);
    const ObjectHandle cell = all[0].key.cell;
    usize left = 0;
    for (const FoliageFoundInstance& found : all) {
        left += found.key.cell != cell ? 1 : 0;
    }

    REQUIRE(left > 0 && left < all.Size());
    REQUIRE(bench.Current().DestroyActor(bench.surface.rig.OwnerOf(cell)));
    Array<ObjectHandle> cells(FoliageAllocator());
    CHECK(bench.surface.rig.Foliage().AppendCells(cells) && cells.Size() == 3);
    CHECK(bench.CountAll() == left);
}

} // namespace rocks::test::foliage_stroke_tests_file
#endif
