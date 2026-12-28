// 칠 제한의 시험이다(Docs/Design/Terrain 8.10.2절 — 에디터 데이터 빌드): 네 값마다 새 평면과 있는
// 평면, 칸 경계, 구멍 붓, 보이는 layer를 허용 목록에 더하기.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <TerrainTools/World/TerrainHoleStroke.h>
#include <TerrainTools/World/TerrainLayerAllowList.h>
#include <TerrainTools/World/TerrainPaintRestriction.h>
#include <TestSupport/Test.h>

#include "TerrainPaintWorldTestSupport.h"

namespace rocks::test::terrain_paint_world::restriction_tests_file {

namespace {

constexpr IntVec2 LeftKey(0, 0);
constexpr IntVec2 RightKey(1, 0);
// 두 칸의 경계(x 7) 위다. 붓이 두 칸에 걸친다.
const Vec2d BorderCenter(7.0, 4.0);
constexpr int32 BorderRow = 4;

bool AllowOn(PaintScene& scene, IntVec2 key, const AssetId& layerInfo) noexcept {
    const ObjectHandle components[] = {PartsComponent(scene.GetWorld(), scene.guid, key)};
    TerrainDiscardChangeSink sink;
    auto changed = ChangeTerrainLayerAllowList(scene.GetWorld(), scene.guid, components, layerInfo,
                                               true, Guid{}, sink);
    return changed && changed.Value() == 1;
}

bool SetLayerLimit(PaintScene& scene, int32 limit) noexcept {
    return scene.GetWorld()
        .With<TerrainProxy>(
            scene.owner,
            [&](TerrainProxy& proxy) noexcept { proxy.maxPaintedLayersPerComponent = limit; })
        .IsOk();
}

bool PaintBorder(PaintScene& scene, TerrainPaintingRestriction restriction,
                 TerrainChangeSink& sink) noexcept {
    TerrainPaintValues paint = PaintValues(1.0f);
    paint.restriction = restriction;
    TerrainPaintStroke stroke(TerrainPaintTool::Paint, scene.guid, scene.base, OpsRock);
    return scene.Paint(stroke, paint, BorderCenter, false, false, sink).IsOk();
}

// 왼쪽 칸에만 바위가 생겼고 경계의 정점은 두 칸 모두 0인지다.
bool PaintedLeftOnly(PaintScene& scene) noexcept {
    return !scene.HasPlane(RightKey, OpsRock) &&
           scene.PlaneAt(LeftKey, OpsRock, IntVec2(PartsQuads - 1, BorderRow)) == 255 &&
           scene.PlaneAt(LeftKey, OpsRock, IntVec2(PartsQuads, BorderRow)) == 0;
}

// 두 칸에 모두 칠해졌고 경계의 값이 같은지다.
bool PaintedBoth(PaintScene& scene) noexcept {
    const int32 left = scene.PlaneAt(LeftKey, OpsRock, IntVec2(PartsQuads, BorderRow));
    return left == 255 && left == scene.PlaneAt(RightKey, OpsRock, IntVec2(0, BorderRow)) &&
           scene.PlaneAt(RightKey, OpsRock, IntVec2(1, BorderRow)) == 255;
}

} // namespace

TEST(Terrain_PaintRestrictionNone) {
    PaintScene scene(2, 1);
    REQUIRE(scene.ready);
    TerrainDiscardChangeSink sink;
    REQUIRE(PaintBorder(scene, TerrainPaintingRestriction::None, sink));
    CHECK(PaintedBoth(scene));
    CHECK(scene.AllowCount(LeftKey) == 0);
}

// 평면을 상한만큼 가진 칸에는 새 layer가 생기지 않는다. 이미 있는 layer는 칠한다.
TEST(Terrain_PaintRestrictionLayerCount) {
    PaintScene scene(2, 1);
    REQUIRE(scene.ready);
    // 경계를 뺀 오른쪽 칸에만 풀이 있다.
    REQUIRE(scene.Fill(scene.base, OpsGrass, {IntVec2(8, 0), IntVec2(14, 7)}, 200));
    REQUIRE(!scene.HasPlane(LeftKey, OpsGrass));
    TerrainDiscardChangeSink sink;
    // 0은 상한이 없다.
    UndoSink undo;
    REQUIRE(PaintBorder(scene, TerrainPaintingRestriction::LayerCount, undo));
    CHECK(PaintedBoth(scene));
    undo.Undo(scene.GetWorld());

    REQUIRE(SetLayerLimit(scene, 1));
    REQUIRE(PaintBorder(scene, TerrainPaintingRestriction::LayerCount, sink));
    CHECK(PaintedLeftOnly(scene));

    REQUIRE(scene.Fill(scene.base, OpsRock, scene.Cell(RightKey), 1));
    REQUIRE(PaintBorder(scene, TerrainPaintingRestriction::LayerCount, sink));
    CHECK(PaintedBoth(scene));
}

TEST(Terrain_PaintRestrictionExistingOnly) {
    PaintScene scene(2, 1);
    REQUIRE(scene.ready);
    UndoSink sink;
    REQUIRE(PaintBorder(scene, TerrainPaintingRestriction::ExistingOnly, sink));
    CHECK(sink.records.IsEmpty());
    CHECK(!scene.Subsystem().HasMergeRequests(scene.guid));

    // 왼쪽 칸 안쪽 한 정점에만 있다.
    REQUIRE(scene.Fill(scene.base, OpsRock, {IntVec2(1, 1), IntVec2(1, 1)}, 9));
    REQUIRE(PaintBorder(scene, TerrainPaintingRestriction::ExistingOnly, sink));
    CHECK(PaintedLeftOnly(scene));
}

TEST(Terrain_PaintRestrictionAllowList) {
    PaintScene scene(2, 1);
    REQUIRE(scene.ready);
    TerrainDiscardChangeSink sink;
    REQUIRE(AllowOn(scene, RightKey, OpsGrass));
    REQUIRE(AllowOn(scene, LeftKey, OpsRock));
    REQUIRE(PaintBorder(scene, TerrainPaintingRestriction::AllowList, sink));
    CHECK(PaintedLeftOnly(scene));
    CHECK(scene.AllowCount(LeftKey) == 1);

    REQUIRE(AllowOn(scene, RightKey, OpsRock));
    REQUIRE(PaintBorder(scene, TerrainPaintingRestriction::AllowList, sink));
    CHECK(PaintedBoth(scene));
}

// 막힌 칸에서는 배타 칠이 내리는 layer도 그대로다. 두 칸의 경계도 같다.
TEST(Terrain_PaintRestrictionKeepsPeers) {
    PaintScene scene(2, 1);
    REQUIRE(scene.ready);
    REQUIRE(scene.Fill(scene.base, OpsGrass, scene.Whole(), 200));
    // 왼쪽 칸에만 바위의 평면이 있고 허용된다.
    REQUIRE(scene.Fill(scene.base, OpsRock, {IntVec2(1, 1), IntVec2(1, 1)}, 9));
    REQUIRE(SetLayerLimit(scene, 1));
    const AssetId peers[] = {OpsGrass};
    for (const TerrainPaintingRestriction restriction :
         {TerrainPaintingRestriction::LayerCount, TerrainPaintingRestriction::ExistingOnly,
          TerrainPaintingRestriction::AllowList}) {
        TerrainPaintValues paint = PaintValues(1.0f);
        paint.restriction = restriction;
        TerrainPaintStroke stroke(TerrainPaintTool::Paint, scene.guid, scene.base, OpsRock);
        REQUIRE(stroke.SetPeers(peers));
        UndoSink sink;
        REQUIRE(scene.Paint(stroke, paint, BorderCenter, false, true, sink));
        CHECK(PaintedLeftOnly(scene));
        CHECK(scene.PlaneAt(LeftKey, OpsGrass, IntVec2(PartsQuads - 1, BorderRow)) == 0);
        CHECK(scene.PlaneAt(LeftKey, OpsGrass, IntVec2(PartsQuads, BorderRow)) == 200);
        CHECK(scene.PlaneAt(RightKey, OpsGrass, IntVec2(0, BorderRow)) == 200);
        CHECK(scene.PlaneAt(RightKey, OpsGrass, IntVec2(1, BorderRow)) == 200);
        sink.Undo(scene.GetWorld());
    }
}

// 병합 결과에 보이지 않는 edit layer에 칠한 것도 목록에 든다. 그래서 지운 뒤에도 칠한다.
TEST(Terrain_PaintRestrictionKeepsHiddenPaint) {
    PaintScene scene(2, 1);
    REQUIRE(scene.ready);
    const Guid clear = scene.AddLayer(1.0f);
    REQUIRE(clear != Guid{});
    REQUIRE(SetTerrainEditLayerAlpha(scene.GetWorld(), scene.owner, clear,
                                     TerrainToolTargetType::Weightmap, 0.0f));
    REQUIRE(scene.Fill(clear, OpsRock, {IntVec2(6, 4), IntVec2(6, 4)}, 40));
    TerrainPaintValues paint = PaintValues(1.0f);
    paint.restriction = TerrainPaintingRestriction::AllowList;
    TerrainPaintStroke stroke(TerrainPaintTool::Paint, scene.guid, clear, OpsRock);
    TerrainDiscardChangeSink sink;
    REQUIRE(scene.Paint(stroke, paint, BorderCenter, false, false, sink));
    REQUIRE(scene.MergeWeights());
    CHECK(scene.MergedWeight(OpsRock, 6, 4) == 0);
    CHECK(scene.AllowCount(LeftKey) == 1);
    CHECK(scene.AllowCount(RightKey) == 0);
    REQUIRE(scene.Fill(clear, OpsRock, scene.Whole(), 0));
    REQUIRE(scene.Paint(stroke, paint, BorderCenter, false, false, sink));
    CHECK(scene.LayerWeight(clear, OpsRock, 6, 4) == 255);
}

// 목록에 없어도 이미 보이는 layer는 칠하고, 칠하면 목록에 든다. 그래서 다 지운 뒤에도 칠한다.
TEST(Terrain_PaintRestrictionKeepsShownLayer) {
    PaintScene scene(2, 1);
    REQUIRE(scene.ready);
    TerrainDiscardChangeSink sink;
    // 위 edit layer가 왼쪽 칸에 바위를 보인다. 고치는 layer에는 평면이 없다.
    const Guid upper = scene.AddLayer(1.0f);
    REQUIRE(upper != Guid{});
    REQUIRE(scene.Fill(upper, OpsRock, {IntVec2(0, 0), IntVec2(6, 7)}, 50));
    REQUIRE(!scene.HasPlane(LeftKey, OpsRock));
    REQUIRE(PaintBorder(scene, TerrainPaintingRestriction::ExistingOnly, sink));
    CHECK(!scene.HasPlane(LeftKey, OpsRock));
    CHECK(scene.AllowCount(LeftKey) == 0);

    REQUIRE(PaintBorder(scene, TerrainPaintingRestriction::AllowList, sink));
    CHECK(PaintedLeftOnly(scene));
    CHECK(scene.AllowCount(LeftKey) == 1);
    CHECK(scene.AllowCount(RightKey) == 0);

    REQUIRE(scene.Fill(scene.base, OpsRock, scene.Whole(), 0));
    REQUIRE(scene.Fill(upper, OpsRock, scene.Whole(), 0));
    REQUIRE(PaintBorder(scene, TerrainPaintingRestriction::AllowList, sink));
    CHECK(PaintedLeftOnly(scene));
    CHECK(scene.AllowCount(LeftKey) == 1);
}

// 지울 때는 칠이 있는 칸이 막히지 않는다.
TEST(Terrain_PaintRestrictionAllowsErase) {
    PaintScene scene(2, 1);
    REQUIRE(scene.ready);
    REQUIRE(scene.Fill(scene.base, OpsRock, scene.Whole(), 200));
    REQUIRE(SetLayerLimit(scene, 1));
    for (const TerrainPaintingRestriction restriction :
         {TerrainPaintingRestriction::LayerCount, TerrainPaintingRestriction::ExistingOnly,
          TerrainPaintingRestriction::AllowList}) {
        TerrainPaintValues paint = PaintValues(1.0f);
        paint.restriction = restriction;
        TerrainPaintStroke stroke(TerrainPaintTool::Paint, scene.guid, scene.base, OpsRock);
        UndoSink sink;
        REQUIRE(scene.Paint(stroke, paint, BorderCenter, true, false, sink));
        CHECK(scene.PlaneAt(LeftKey, OpsRock, IntVec2(PartsQuads, BorderRow)) == 0);
        CHECK(scene.PlaneAt(RightKey, OpsRock, IntVec2(0, BorderRow)) == 0);
        sink.Undo(scene.GetWorld());
    }
}

// 보이지 않는 칠을 한 번에 다 지워도 다시 칠할 수 있다. 구멍 붓도 같다.
TEST(Terrain_PaintRestrictionKeepsErasedPaint) {
    PaintScene scene(2, 1);
    REQUIRE(scene.ready);
    const Guid clear = scene.AddLayer(1.0f);
    REQUIRE(clear != Guid{});
    REQUIRE(SetTerrainEditLayerAlpha(scene.GetWorld(), scene.owner, clear,
                                     TerrainToolTargetType::Weightmap, 0.0f));
    const TerrainVertexRect spot{IntVec2(6, 4), IntVec2(6, 4)};
    REQUIRE(scene.Fill(clear, OpsRock, spot, 255));
    REQUIRE(scene.AllowCount(LeftKey) == 0);
    TerrainPaintValues paint = PaintValues(1.0f);
    paint.restriction = TerrainPaintingRestriction::AllowList;
    TerrainPaintStroke stroke(TerrainPaintTool::Paint, scene.guid, clear, OpsRock);
    TerrainDiscardChangeSink sink;
    auto erased = scene.Paint(stroke, paint, Vec2d(6.0, 4.0), true, false, sink);
    REQUIRE(erased);
    CHECK((erased.Value() == IntRect(IntVec2(6, 4), IntVec2(7, 5))));
    CHECK(scene.AllowCount(LeftKey) == 1 && scene.AllowCount(RightKey) == 0);
    REQUIRE(scene.MergeWeights());
    auto painted = scene.Paint(stroke, paint, Vec2d(4.0, 4.0), false, false, sink);
    REQUIRE(painted);
    CHECK(!painted.Value().IsEmpty());

    REQUIRE(scene.Fill(clear, EngineTerrainHoleLayerId, spot, 255));
    const TerrainHoleStroke holes(scene.guid, clear);
    const TerrainBrushPosition positions[] = {{Vec2d(6.0, 4.0), true}};
    auto filled =
        holes.Apply(scene.GetWorld(), paint.BrushValues(scene.shared),
                    TerrainPaintingRestriction::AllowList, TerrainStrokeBrush{}, positions, sink);
    REQUIRE(filled);
    CHECK(!filled.Value().IsEmpty() && scene.AllowCount(LeftKey) == 2);
}

// 칠하기 전에 어디에 칠해지는지 묻는다. 차례는 그대로다.
TEST(Terrain_PaintRestrictionPaintable) {
    PaintScene scene(3, 1);
    REQUIRE(scene.ready);
    REQUIRE(scene.Fill(scene.base, OpsRock, {IntVec2(10, 1), IntVec2(10, 1)}, 9));
    REQUIRE(AllowOn(scene, IntVec2(2, 0), OpsRock));
    const auto keep = [&](TerrainPaintingRestriction restriction,
                          Span<const int32> expected) noexcept {
        Array<ObjectHandle> components(TerrainAllocator());
        for (int32 x = 0; x < 3; ++x) {
            CHECK(components.TryPushBack(
                PartsComponent(scene.GetWorld(), scene.guid, IntVec2(x, 0))));
        }

        CHECK(KeepTerrainPaintable(scene.GetWorld(), scene.base, OpsRock, restriction, components));
        bool isSame = components.Size() == expected.Size();
        for (usize index = 0; isSame && index < expected.Size(); ++index) {
            isSame = components[index] ==
                     PartsComponent(scene.GetWorld(), scene.guid, IntVec2(expected[index], 0));
        }

        return isSame;
    };
    const int32 all[] = {0, 1, 2};
    const int32 painted[] = {1};
    const int32 allowed[] = {1, 2};
    CHECK(keep(TerrainPaintingRestriction::None, all));
    CHECK(keep(TerrainPaintingRestriction::LayerCount, all));
    CHECK(keep(TerrainPaintingRestriction::ExistingOnly, painted));
    CHECK(keep(TerrainPaintingRestriction::AllowList, allowed));

    Array<ObjectHandle> stranger(TerrainAllocator());
    REQUIRE(stranger.TryPushBack(scene.owner));
    CHECK(!KeepTerrainPaintable(scene.GetWorld(), scene.base, OpsRock,
                                TerrainPaintingRestriction::ExistingOnly, stranger));
}

// 구멍 붓도 같은 제한을 따른다.
TEST(Terrain_PaintRestrictionHoles) {
    PaintScene scene(2, 1);
    REQUIRE(scene.ready);
    TerrainDiscardChangeSink sink;
    const TerrainHoleStroke stroke(scene.guid, scene.base);
    const TerrainSculptValues values = PaintValues(1.0f).BrushValues(scene.shared);
    const TerrainBrushPosition positions[] = {{BorderCenter, false}};
    const auto dig = [&](TerrainPaintingRestriction restriction) noexcept {
        return stroke
            .Apply(scene.GetWorld(), values, restriction, TerrainStrokeBrush{}, positions, sink)
            .IsOk();
    };
    REQUIRE(dig(TerrainPaintingRestriction::ExistingOnly));
    CHECK(!scene.HasPlane(LeftKey, EngineTerrainHoleLayerId));
    REQUIRE(AllowOn(scene, LeftKey, EngineTerrainHoleLayerId));
    REQUIRE(dig(TerrainPaintingRestriction::AllowList));
    CHECK(scene.PlaneAt(LeftKey, EngineTerrainHoleLayerId, IntVec2(6, BorderRow)) == 255);
    CHECK(scene.PlaneAt(LeftKey, EngineTerrainHoleLayerId, IntVec2(7, BorderRow)) == 0);
    CHECK(!scene.HasPlane(RightKey, EngineTerrainHoleLayerId));
    REQUIRE(dig(TerrainPaintingRestriction::None));
    CHECK(scene.PlaneAt(RightKey, EngineTerrainHoleLayerId, IntVec2(0, BorderRow)) == 255);
}

} // namespace rocks::test::terrain_paint_world::restriction_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
