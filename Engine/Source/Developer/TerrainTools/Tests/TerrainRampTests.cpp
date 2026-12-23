// 경사로의 시험이다(Docs/Design/Terrain 8.9.5절 — 에디터 데이터 빌드): 식(감쇠, 끝과 가장자리,
// 비스듬한 방향, 뒤집은 점, 높이 끝), 사각형, World 적용(합성 높이, 되돌리기, 병합 예약, 거부).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Terrain/TerrainHeightCodec.h>
#include <Terrain/World/TerrainSelection.h>
#include <TerrainTools/Sculpt/TerrainRamp.h>
#include <TerrainTools/World/TerrainRampOps.h>
#include <TestSupport/Test.h>

#include "TerrainSculptTestSupport.h"
#include "TerrainSculptWorldTestSupport.h"

namespace rocks::test::terrain_sculpt_world::ramp_tests_file {

using namespace terrain_sculpt;

namespace {

constexpr uint32 RampSeed = 5;
constexpr uint32 RampWholeRange = 65536;
constexpr double RampUnits = 128.0;

// 16 bit 높이를 로컬 높이로 바꾼다.
double RampLocal(double height) noexcept {
    return (height - 32768.0) / RampUnits;
}

TerrainRamp MakeRamp(Vec2d start, double startHeight, Vec2d end, double endHeight, double halfWidth,
                     double sideFalloff) noexcept {
    TerrainRamp ramp;
    ramp.start = Vec3d(start.x, start.y, RampLocal(startHeight));
    ramp.end = Vec3d(end.x, end.y, RampLocal(endHeight));
    ramp.halfWidth = halfWidth;
    ramp.sideFalloff = sideFalloff;
    return ramp;
}

} // namespace

// 가로로 놓은 경사로를 손으로 계산한다. 끝과 가장자리의 정점도 든다.
TEST(Terrain_RampAlongX) {
    const TerrainHeightGrid before = SculptRandomGrid(RampSeed, 0, RampWholeRange);
    TerrainHeightGrid flat = SculptCopy(before);
    MakeRamp(Vec2d(2.0, 8.0), 20000.0, Vec2d(12.0, 8.0), 30000.0, 2.0, 0.0).Apply(flat);
    TerrainHeightGrid soft = SculptCopy(before);
    MakeRamp(Vec2d(2.0, 8.0), 20000.0, Vec2d(12.0, 8.0), 30000.0, 2.0, 1.0).Apply(soft);
    for (int32 y = before.bounds.min.y; y < before.bounds.max.y; ++y) {
        for (int32 x = before.bounds.min.x; x < before.bounds.max.x; ++x) {
            const int32 old = before.At(x, y);
            const int32 side = math::Abs(y - 8);
            const bool isInside = x >= 2 && x <= 12 && side <= 2;
            const int32 center = 20000 + 1000 * (x - 2);
            CHECK(flat.At(x, y) == (isInside ? center : old));
            // 감쇠 1이면 가운데만 온전하고, 한 정점 옆은 절반, 가장자리는 그대로다.
            const int32 wanted = side == 0 ? center : (side == 1 ? (old + center) / 2 : old);
            CHECK(math::Abs(static_cast<int32>(soft.At(x, y)) - (isInside ? wanted : old)) <= 1);
        }
    }
}

// 비스듬한 경사로는 가운데 선까지의 거리로 정한다. 두 점을 뒤집어도 같다.
TEST(Terrain_RampDiagonal) {
    const TerrainHeightGrid before = SculptRandomGrid(RampSeed, 0, RampWholeRange);
    const TerrainRamp ramp =
        MakeRamp(Vec2d(0.0, 6.0), 10000.0, Vec2d(9.0, 15.0), 55000.0, 3.0, 0.5);
    TerrainHeightGrid actual = SculptCopy(before);
    ramp.Apply(actual);
    TerrainRamp turned = ramp;
    turned.start = ramp.end;
    turned.end = ramp.start;
    TerrainHeightGrid reversed = SculptCopy(before);
    turned.Apply(reversed);
    usize changed = 0;
    const double half = math::Sqrt(0.5);
    for (int32 y = before.bounds.min.y; y < before.bounds.max.y; ++y) {
        for (int32 x = before.bounds.min.x; x < before.bounds.max.x; ++x) {
            const int32 old = before.At(x, y);
            const int32 along = x + (y - 6);
            const double side = math::Abs(static_cast<double>(x - (y - 6))) * half;
            int32 wanted = old;
            if (along >= 0 && along <= 18 && side <= 3.0) {
                const double amount =
                    side <= 1.5 ? 1.0
                                : 0.5 - 0.5 * math::Cos(math::Pi<double> * (3.0 - side) / 1.5);
                const double target = 10000.0 + 2500.0 * along;
                wanted = static_cast<int32>(old + (target - old) * amount);
                changed += wanted != old ? 1 : 0;
            }

            CHECK(math::Abs(static_cast<int32>(actual.At(x, y)) - wanted) <= 1);
            CHECK(math::Abs(static_cast<int32>(reversed.At(x, y)) -
                            static_cast<int32>(actual.At(x, y))) <= 1);
        }
    }

    CHECK(changed > 30);
    CHECK(actual.At(0, 6) == 10000);
    CHECK(actual.At(9, 15) == 55000);
}

// 높이 범위 밖의 끝점은 기울기를 지키고 결과만 자른다.
TEST(Terrain_RampClampsHeights) {
    TerrainHeightGrid grid = SculptEmptyGrid();
    MakeRamp(Vec2d(0.0, 8.0), -10000.0, Vec2d(10.0, 8.0), 90000.0, 1.0, 0.0).Apply(grid);
    CHECK(grid.At(0, 8) == 0);
    CHECK(grid.At(1, 8) == 0);
    CHECK(grid.At(3, 8) == 20000);
    CHECK(grid.At(7, 8) == 60000);
    CHECK(grid.At(8, 8) == 65535);
    CHECK(grid.At(10, 8) == 65535);
}

// 가장자리 위의 정점은 반올림에 상관없이 양쪽이 같다. 곱과 나눗셈의 순서에 따라 거리가 반폭보다
// 조금 커지는 길이들이다.
TEST(Terrain_RampKeepsEdgeRows) {
    const uint16 outside = SculptEmptyGrid().At(5, 8);
    for (const double length : {91.0, 93.0, 99.0, 105.0, 117.0}) {
        TerrainHeightGrid grid = SculptEmptyGrid();
        const TerrainRamp ramp =
            MakeRamp(Vec2d(0.0, 8.0), 40000.0, Vec2d(length, 8.0), 40000.0, 3.0, 0.0);
        ramp.Apply(grid);
        for (int32 x = 0; x < grid.bounds.max.x; ++x) {
            CHECK(grid.At(x, 5) == 40000);
            CHECK(grid.At(x, 11) == 40000);
            CHECK(grid.At(x, 4) == outside);
            CHECK(grid.At(x, 12) == outside);
        }

        const IntRect bounds = ramp.Bounds(IntRect(IntVec2(0, 0), IntVec2(200, 200)));
        CHECK(bounds.min.y == 5 && bounds.max.y == 12);
    }
}

TEST(Terrain_RampBounds) {
    const IntRect extent(IntVec2(0, 0), IntVec2(15, 15));
    const TerrainRamp ramp =
        MakeRamp(Vec2d(3.5, 4.0), 30000.0, Vec2d(8.25, 4.0), 30000.0, 2.5, 0.4);
    CHECK((ramp.Bounds(extent) == IntRect(IntVec2(4, 2), IntVec2(9, 7))));
    // 지형 끝에서 자르고, 밖이면 비어 있다.
    CHECK((MakeRamp(Vec2d(-1.0e12, 1.0), 0.0, Vec2d(1.0e12, 1.0), 0.0, 3.0, 0.4).Bounds(extent) ==
           IntRect(IntVec2(0, 0), IntVec2(15, 5))));
    CHECK(
        MakeRamp(Vec2d(20.0, 1.0), 0.0, Vec2d(30.0, 1.0), 0.0, 3.0, 0.4).Bounds(extent).IsEmpty());
    CHECK(
        MakeRamp(Vec2d(1.0, -9.0), 0.0, Vec2d(5.0, -9.0), 0.0, 3.0, 0.4).Bounds(extent).IsEmpty());

    // XY가 같은 두 점에는 방향이 없다.
    const TerrainRamp still = MakeRamp(Vec2d(3.0, 5.0), 0.0, Vec2d(3.0, 5.0), 60000.0, 3.0, 0.4);
    CHECK(still.IsValid() && !still.HasDirection());
    CHECK(still.Bounds(extent).IsEmpty());
    const TerrainHeightGrid before = SculptRandomGrid(RampSeed, 0, RampWholeRange);
    TerrainHeightGrid kept = SculptCopy(before);
    still.Apply(kept);
    CHECK(SculptSameGrid(kept, before));

    TerrainRamp broken = ramp;
    CHECK(broken.IsValid());
    broken.halfWidth = 0.0;
    CHECK(!broken.IsValid());
    broken = ramp;
    broken.sideFalloff = 1.5;
    CHECK(!broken.IsValid());
    broken = ramp;
    broken.end.z = math::Sqrt(-1.0);
    CHECK(!broken.IsValid());
}

// 위 layer에 만들어도 합친 높이가 경사로가 된다(alpha 0.5). 되돌리면 처음과 같다.
TEST(Terrain_AddRampCombinesLayers) {
    SculptScene scene(2, 2, true);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const Guid upper = scene.AddLayer(0.5f);
    REQUIRE(upper != Guid{});
    Array<PartsValues> before(TerrainAllocator());
    REQUIRE(PartsRead(world, scene.guid, before));
    // 고른 영역은 경사로를 막지 않는다.
    TerrainSelection* selection = scene.Subsystem().FindSelection(scene.guid);
    REQUIRE(selection != nullptr);
    const float whole[] = {1.0f};
    REQUIRE(selection->WriteRegion(IntVec2(7, 7), IntVec2(7, 7), whole));

    const TerrainRamp ramp =
        MakeRamp(Vec2d(2.0, 7.0), 31000.0, Vec2d(12.0, 7.0), 33000.0, 1.0, 0.0);
    UndoSink sink;
    auto added = AddTerrainRamp(world, scene.guid, upper, ramp, true, sink);
    REQUIRE(added);
    CHECK((added.Value() == IntRect(IntVec2(2, 6), IntVec2(13, 9))));
    Array<ObjectHandle> requested(TerrainAllocator());
    REQUIRE(PartsTakeRequests(world, scene.guid, TerrainMergeKind::Heightmap, requested));
    CHECK(requested.Size() == 4);
    for (const ObjectHandle component : requested) {
        REQUIRE(scene.Subsystem().RequestMerge(scene.guid, component, TerrainMergeKind::Heightmap));
    }

    REQUIRE(PartsMerge(world, scene.guid));
    for (int32 x = 2; x <= 12; ++x) {
        const int32 wanted = 31000 + 200 * (x - 2);
        CHECK(math::Abs(static_cast<int32>(scene.MergedHeight(x, 7)) - wanted) <= 1);
        CHECK(scene.LayerHeight(scene.base, x, 7) == PartsHeight(static_cast<usize>(x), 7));
    }

    CHECK(scene.MergedHeight(7, 4) == PartsHeight(7, 4));
    sink.Undo(world);
    REQUIRE(scene.Subsystem().RequestFullMerge(scene.guid, TerrainMergeKind::Heightmap));
    REQUIRE(PartsMerge(world, scene.guid));
    Array<PartsValues> after(TerrainAllocator());
    REQUIRE(PartsRead(world, scene.guid, after));
    CHECK(PartsSame(before, after, true));

    // 합치지 않으면 이 layer의 값이 경사로가 된다.
    auto alone = AddTerrainRamp(world, scene.guid, upper, ramp, false, sink);
    REQUIRE(alone);
    CHECK(scene.LayerHeight(upper, 2, 7) == 31000);
    CHECK(scene.LayerHeight(upper, 12, 7) == 33000);
    CHECK(scene.logs.ToolErrors() == 0);
}

TEST(Terrain_AddRampRefuses) {
    SculptScene scene(1, 1, false);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    UndoSink sink;
    const TerrainRamp ramp = MakeRamp(Vec2d(1.0, 3.0), 31000.0, Vec2d(6.0, 3.0), 33000.0, 1.0, 0.4);
    const auto failed = [&](const Guid& terrain, const Guid& layer, const TerrainRamp& used,
                            ErrorCode expected) noexcept {
        auto added = AddTerrainRamp(world, terrain, layer, used, true, sink);
        return !added && added.Error() == expected && sink.records.IsEmpty() &&
               !scene.Subsystem().HasMergeRequests(scene.guid);
    };
    TerrainRamp broken = ramp;
    broken.halfWidth = -1.0;
    CHECK(failed(scene.guid, scene.base, broken, ErrorCode::InvalidArgument));
    CHECK(failed(Guid{3, 4}, scene.base, ramp, ErrorCode::NotFound));
    CHECK(failed(scene.guid, Guid{3, 4}, ramp, ErrorCode::NotFound));
    REQUIRE(SetTerrainEditLayerLocked(world, scene.owner, scene.base, true));
    CHECK(failed(scene.guid, scene.base, ramp, ErrorCode::PermissionDenied));
    REQUIRE(SetTerrainEditLayerLocked(world, scene.owner, scene.base, false));

    // 지형 밖의 경사로와 방향 없는 경사로는 실패가 아니라 아무것도 바꾸지 않는다.
    TerrainRamp away = ramp;
    away.start.y = -20.0;
    away.end.y = -20.0;
    TerrainRamp still = ramp;
    still.end = Vec3d(still.start.x, still.start.y, 40.0);
    for (const TerrainRamp& used : {away, still}) {
        auto added = AddTerrainRamp(world, scene.guid, scene.base, used, true, sink);
        REQUIRE(added);
        CHECK(added.Value().IsEmpty());
        CHECK(sink.records.IsEmpty());
    }

    CHECK(scene.logs.ToolErrors() == 0);
}

} // namespace rocks::test::terrain_sculpt_world::ramp_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
