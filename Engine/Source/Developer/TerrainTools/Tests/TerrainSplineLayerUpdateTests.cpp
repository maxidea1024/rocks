// spline layer 갱신 시험이다(Docs/Design/Terrain 8.12.3절, 8.12.8절): spline대로 바뀌는 높이와
// 병합, 같은 값, 지운 spline, 없는 layer, 칠과 칠 layer의 문제, 읽지 못한 변조, component 경계,
// 칠 layer를 바꿀 때 건너뛰는 spline layer.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "../Private/World/TerrainEditLayerOpsShared.h"
#include "../Private/World/TerrainWeightPlaneOps.h"

#include <Base/InitializerList.h>
#include <Terrain/Edit/TerrainMergedData.h>
#include <TerrainTools/Spline/TerrainSplineLayerUpdate.h>
#include <TerrainTools/Spline/TerrainSplineUpdateOutcome.h>
#include <TerrainTools/World/TerrainCreateTargetLayer.h>
#include <TerrainTools/World/TerrainTargetLayerOps.h>

#include "TerrainSplineUpdateTestSupport.h"

namespace rocks::test::terrain_spline_layer_update_tests_file {

using namespace rocks::test::terrain_edit_layer_ops;
using namespace rocks::test::terrain_spline;

namespace {

constexpr double UpdateHeight = 100.0;
constexpr int32 UpdateRow = 30;
constexpr int32 UpdateColumn = 30;

constexpr usize UpdateIndex(int32 x, int32 y) noexcept {
    return static_cast<usize>(y) * OpsSide + static_cast<usize>(x);
}

constexpr usize UpdateCenter = UpdateIndex(UpdateColumn, UpdateRow);

Vec3d UpdateAt(double x, double z = UpdateHeight) noexcept {
    return Vec3d(x, static_cast<double>(UpdateRow), z);
}

Result<void> UpdateRun(OpsScene& scene, TerrainSplineModulationSource& modulation,
                       TerrainSplineUpdateOutcome& outcome) noexcept {
    return TerrainSplineLayerUpdate::Process(scene.GetWorld(), OpsTerrainGuid(), modulation,
                                             outcome);
}

// 칠 layer 하나(이름 Grass)를 주인의 목록에 넣는다. layerInfo가 null이면 이름만 있는 자리다.
Name UpdateAddTarget(OpsScene& scene, const char* text, const AssetId& layerInfo) noexcept {
    const Name name = scene.fixture.Intern(text);
    const TerrainCreateTargetLayer layers[] = {{.name = name, .layerInfo = layerInfo}};
    CHECK(AddTerrainTargetLayers(scene.GetWorld(), scene.owner, layers));
    return name;
}

uint16 UpdateMergedHeight(OpsScene& scene) noexcept {
    OpsNoPaintLayers paint;
    World& world = scene.GetWorld();
    CHECK(TerrainWorldMerge::Process(world, OpsTerrainGuid(), paint, TerrainTestCollision(),
                                     world.Access()));
    uint16 height = 0;
    CHECK(world.With<TerrainComponent>(scene.component, [&](TerrainComponent& component) noexcept {
        REQUIRE(component.EditData() != nullptr);
        REQUIRE(component.EditData()->merged.heights.Size() == OpsVertices);
        height = component.EditData()->merged.heights[UpdateCenter];
    }));
    return height;
}

} // namespace

// spline을 놓으면 그 자리의 높이가 바뀌고, 바뀐 component의 병합과 재저장이 예약된다. 다시 해도
// 값이 같으면 아무것도 바뀌지 않는다.
TEST(Terrain_SplineLayerUpdateRaisesTerrain) {
    OpsScene scene;
    REQUIRE(scene.ready);
    const UpdateSpline spline =
        AddUpdateSpline(scene.GetWorld(), scene.owner, UpdateAt(10.0), UpdateAt(50.0));
    REQUIRE(spline.IsReady());
    REQUIRE(scene.Subsystem().ClearModifiedProxies(OpsTerrainGuid()));
    UpdateModulation modulation;
    TerrainSplineUpdateOutcome outcome;
    REQUIRE(UpdateRun(scene, modulation, outcome));
    CHECK(outcome.heightComponents == 1);
    CHECK(outcome.weightComponents == 0);
    CHECK(outcome.issues.IsEmpty());
    CHECK(modulation.calls == 0);
    CHECK(scene.HasMerge());
    const TerrainInfo* info = scene.Subsystem().FindInfo(OpsTerrainGuid());
    REQUIRE(info != nullptr);
    CHECK(info->ModifiedProxies().Size() == 1);

    {
        const TerrainEditLayerData layer = scene.Entry(scene.component, OpsSplines);
        REQUIRE(layer.heightAlpha.Size() == OpsVertices);
        CHECK(IsSplineHeight(layer.heights[UpdateCenter], UpdateHeight));
        CHECK(layer.heightAlpha[UpdateCenter] ==
              (TerrainAlphaCodec::FlagMin | TerrainAlphaCodec::FlagMax));
        // spline이 닿지 않은 정점은 평면이 없을 때와 같은 값이다.
        CHECK(layer.heights[UpdateIndex(UpdateColumn, 50)] == TerrainHeightCodec::DefaultHeight);
        CHECK(layer.heightAlpha[UpdateIndex(UpdateColumn, 50)] == 0);
    }

    // spline이 아래 결과를 대신하고 위 layer가 그 위에 더한다.
    const double upper = (OpsUpperHeight - 32768.0) / 128.0;
    CHECK(IsSplineHeight(UpdateMergedHeight(scene), UpdateHeight + upper));

    CHECK(scene.Subsystem().ClearModifiedProxies(OpsTerrainGuid()));
    REQUIRE(UpdateRun(scene, modulation, outcome));
    CHECK(outcome.heightComponents == 0);
    CHECK(outcome.weightComponents == 0);
    CHECK(!scene.HasMerge());
    CHECK(info->ModifiedProxies().IsEmpty());
}

// 점을 옮기면 옛 자리는 중립으로 돌아가고, segment를 지우면 layer가 빈다.
TEST(Terrain_SplineLayerUpdateFollowsEdits) {
    OpsScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const UpdateSpline spline = AddUpdateSpline(world, scene.owner, UpdateAt(10.0), UpdateAt(50.0));
    REQUIRE(spline.IsReady());
    UpdateModulation modulation;
    TerrainSplineUpdateOutcome outcome;
    REQUIRE(UpdateRun(scene, modulation, outcome));

    for (const ObjectHandle point : {spline.start, spline.end}) {
        CHECK(world.With<TerrainSplinePoint>(
            point, [](TerrainSplinePoint& value) noexcept { value.location.y = 50.0; }));
    }

    REQUIRE(UpdateRun(scene, modulation, outcome));
    CHECK(outcome.heightComponents == 1);
    {
        const TerrainEditLayerData moved = scene.Entry(scene.component, OpsSplines);
        CHECK(moved.heights[UpdateCenter] == TerrainHeightCodec::DefaultHeight);
        CHECK(IsSplineHeight(moved.heights[UpdateIndex(UpdateColumn, 50)], UpdateHeight));
    }

    CHECK(world.With<TerrainSplinesComponent>(
        spline.component, [&](TerrainSplinesComponent& value) noexcept {
            return world.Objects().ClearReferences(world.Access(), spline.component,
                                                   value.segments);
        }));
    REQUIRE(UpdateRun(scene, modulation, outcome));
    CHECK(outcome.heightComponents == 1);
    const TerrainEditLayerData cleared = scene.Entry(scene.component, OpsSplines);
    CHECK(OpsAllHeights(cleared, TerrainHeightCodec::DefaultHeight));
    CHECK(cleared.heightAlpha.IsEmpty());
}

// spline layer가 없으면 할 일이 없다. 잠기거나 숨은 spline layer는 갱신한다. 없는 지형은
// NotFound다.
TEST(Terrain_SplineLayerUpdateNeedsLayer) {
    UpdateModulation modulation;
    TerrainSplineUpdateOutcome outcome;
    {
        // Base layer 하나뿐이다.
        OpsScene scene(1);
        REQUIRE(scene.ready);
        auto layer = TerrainSplineLayerUpdate::FindLayer(scene.GetWorld(), scene.owner);
        REQUIRE(layer);
        CHECK(!layer.Value());
        REQUIRE(AddUpdateSpline(scene.GetWorld(), scene.owner, UpdateAt(10.0), UpdateAt(50.0))
                    .IsReady());
        CHECK(UpdateRun(scene, modulation, outcome));
        CHECK(outcome.heightComponents == 0);
        CHECK(!scene.HasMerge());
    }

    OpsScene scene;
    REQUIRE(scene.ready);
    auto layer = TerrainSplineLayerUpdate::FindLayer(scene.GetWorld(), scene.owner);
    REQUIRE(layer);
    REQUIRE(layer.Value());
    CHECK(*layer.Value() == OpsLayerGuid(OpsSplines));
    scene.ChangeLayer(OpsSplines, [](TerrainEditLayer& value) noexcept {
        value.locked = true;
        value.visible = false;
    });
    REQUIRE(
        AddUpdateSpline(scene.GetWorld(), scene.owner, UpdateAt(10.0), UpdateAt(50.0)).IsReady());
    CHECK(UpdateRun(scene, modulation, outcome));
    CHECK(outcome.heightComponents == 1);

    auto missing =
        TerrainSplineLayerUpdate::Process(scene.GetWorld(), OpsMissingGuid(), modulation, outcome);
    REQUIRE(!missing);
    CHECK(missing.Error() == ErrorCode::NotFound);
}

// segment의 이름이 가리키는 칠 layer를 칠한다. 목록에 없거나 layer info가 없는 이름은 문제로
// 알리고 높이만 바꾼다.
TEST(Terrain_SplineLayerUpdatePaints) {
    OpsScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const Name grass = UpdateAddTarget(scene, "Grass", OpsGrass);
    const Name empty = UpdateAddTarget(scene, "Empty", {});
    const UpdateSpline spline =
        AddUpdateSpline(world, scene.owner, UpdateAt(10.0), UpdateAt(50.0), grass);
    REQUIRE(spline.IsReady());
    UpdateModulation modulation;
    TerrainSplineUpdateOutcome outcome;
    REQUIRE(UpdateRun(scene, modulation, outcome));
    CHECK(outcome.heightComponents == 1);
    CHECK(outcome.weightComponents == 1);
    CHECK(outcome.issues.IsEmpty());
    CHECK(modulation.calls == 1);
    CHECK(modulation.last == OpsGrass);
    {
        const TerrainEditLayerData layer = scene.Entry(scene.component, OpsSplines);
        const TerrainEditLayerWeights* plane = layer.FindWeights(OpsGrass);
        REQUIRE(plane != nullptr);
        CHECK(plane->weights[UpdateCenter] == 255);
        CHECK(plane->weights[UpdateIndex(UpdateColumn, 50)] == 0);
    }

    const auto rename = [&](Name name) noexcept {
        CHECK(world.With<TerrainSplineSegment>(
            spline.segment,
            [&](TerrainSplineSegment& segment) noexcept { segment.layerName = name; }));
        CHECK(UpdateRun(scene, modulation, outcome));
    };
    rename(empty);
    CHECK(outcome.weightComponents == 1);
    REQUIRE(outcome.issues.Size() == 1);
    CHECK(outcome.issues[0].kind == TerrainSplineLayerIssueKind::NoLayerInfo);
    CHECK(outcome.issues[0].layerName == empty);
    // 칠이 없는 평면은 지운다.
    CHECK(scene.Entry(scene.component, OpsSplines).weights.IsEmpty());

    auto unknown = scene.fixture.names.TryIntern("Unknown");
    REQUIRE(unknown);
    rename(unknown.Value());
    REQUIRE(outcome.issues.Size() == 1);
    CHECK(outcome.issues[0].kind == TerrainSplineLayerIssueKind::UnknownLayer);
    CHECK(!outcome.HasStaleWeights());
}

// 변조를 읽지 못하면 그 칠 layer의 weight만 옛것이고 높이는 새것이다. tiling이 0이면 변조 없이
// 칠한다.
TEST(Terrain_SplineLayerUpdateKeepsUnreadable) {
    OpsScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const Name grass = UpdateAddTarget(scene, "Grass", OpsGrass);
    const UpdateSpline spline =
        AddUpdateSpline(world, scene.owner, UpdateAt(10.0), UpdateAt(50.0), grass);
    REQUIRE(spline.IsReady());
    UpdateModulation modulation;
    TerrainSplineUpdateOutcome outcome;
    REQUIRE(UpdateRun(scene, modulation, outcome));

    for (const ObjectHandle point : {spline.start, spline.end}) {
        CHECK(world.With<TerrainSplinePoint>(
            point, [](TerrainSplinePoint& value) noexcept { value.location.y = 50.0; }));
    }

    modulation.error = ErrorCode::IoError;
    REQUIRE(UpdateRun(scene, modulation, outcome));
    CHECK(outcome.heightComponents == 1);
    CHECK(outcome.weightComponents == 0);
    CHECK(outcome.HasStaleWeights());
    REQUIRE(outcome.issues.Size() == 1);
    CHECK(outcome.issues[0].kind == TerrainSplineLayerIssueKind::UnreadableModulation);
    CHECK(outcome.issues[0].error == ErrorCode::IoError);
    {
        const TerrainEditLayerData layer = scene.Entry(scene.component, OpsSplines);
        const TerrainEditLayerWeights* plane = layer.FindWeights(OpsGrass);
        REQUIRE(plane != nullptr);
        CHECK(plane->weights[UpdateCenter] == 255);
        CHECK(layer.heights[UpdateCenter] == TerrainHeightCodec::DefaultHeight);
    }

    // 모두 0인 텍스처는 bias를 빼서 칠을 줄인다.
    TerrainSplineModulation texture;
    texture.size = IntVec2(1, 1);
    REQUIRE(texture.samples.TryPushBack(0.0f));
    modulation.error = ErrorCode::None;
    modulation.modulation = &texture;
    REQUIRE(UpdateRun(scene, modulation, outcome));
    CHECK(outcome.issues.IsEmpty());
    const usize moved = UpdateIndex(UpdateColumn, 50);
    {
        const TerrainEditLayerData layer = scene.Entry(scene.component, OpsSplines);
        const TerrainEditLayerWeights* plane = layer.FindWeights(OpsGrass);
        REQUIRE(plane != nullptr);
        CHECK(plane->weights[moved] == 127);
        CHECK(plane->weights[UpdateCenter] == 0);
    }

    texture.tiling = 0.0f;
    REQUIRE(UpdateRun(scene, modulation, outcome));
    REQUIRE(outcome.issues.Size() == 1);
    CHECK(outcome.issues[0].kind == TerrainSplineLayerIssueKind::BadTiling);
    CHECK(!outcome.HasStaleWeights());
    const TerrainEditLayerData layer = scene.Entry(scene.component, OpsSplines);
    REQUIRE(layer.FindWeights(OpsGrass) != nullptr);
    CHECK(layer.FindWeights(OpsGrass)->weights[moved] == 255);
}

// 칠이 높이보다 넓은 spline이 component 경계의 바로 앞에서 끝나도, 두 component의 겹친 정점은
// 같다. 레벨을 다시 열 때 맞출 것이 없다.
TEST(Terrain_SplineLayerUpdateAgreesAtBorders) {
    OpsScene scene(OpsLayerCount, false, true);
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const Name grass = UpdateAddTarget(scene, "Grass", OpsGrass);
    // 경계의 정점은 x = 63이다. 높이의 폭은 61까지, 칠은 그 너머까지 간다.
    const UpdateSpline spline =
        AddUpdateSpline(world, scene.owner, UpdateAt(20.0), UpdateAt(56.0), grass);
    REQUIRE(spline.IsReady());
    for (const ObjectHandle point : {spline.start, spline.end}) {
        CHECK(world.With<TerrainSplinePoint>(point, [](TerrainSplinePoint& value) noexcept {
            // 세로로 선 두 점이 경계 가까이에서 칠만 넘긴다.
            value.rotation.yaw = 90.0;
            value.location = Vec3d(57.0, value.location.x, 100.0);
            value.layerWidthRatio = 2.5f;
        }));
    }

    UpdateModulation modulation;
    TerrainSplineUpdateOutcome outcome;
    REQUIRE(UpdateRun(scene, modulation, outcome));
    CHECK(outcome.heightComponents == 1);
    CHECK(outcome.weightComponents == 2);

    const TerrainEditLayerData left = scene.Entry(scene.component, OpsSplines);
    const TerrainEditLayerData right = scene.Entry(scene.regionComponent, OpsSplines);
    const TerrainEditLayerWeights* leftPlane = left.FindWeights(OpsGrass);
    const TerrainEditLayerWeights* rightPlane = right.FindWeights(OpsGrass);
    REQUIRE(leftPlane != nullptr);
    REQUIRE(rightPlane != nullptr);
    for (int32 y = 0; y < OpsSide; ++y) {
        CHECK(leftPlane->weights[UpdateIndex(OpsQuads, y)] ==
              rightPlane->weights[UpdateIndex(0, y)]);
    }

    TerrainDiscardChangeSink sink;
    auto edit = TerrainWorldEdit::Open(world, OpsTerrainGuid(), sink);
    REQUIRE(edit);
    auto reconciled = edit.Value().Data().ReconcileSharedVertices("Splines");
    REQUIRE(reconciled);
    CHECK(reconciled.Value() == 0);
    CHECK(scene.logs.ToolErrors() == 0);
}

// 칠 layer의 layer info를 바꾸거나 뺄 때 spline layer의 평면은 옮기지 않고 갱신을 요청한다.
TEST(Terrain_SplineLayerUpdateOwnsItsWeights) {
    OpsScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    const Name grass = UpdateAddTarget(scene, "Grass", OpsGrass);
    REQUIRE(AddUpdateSpline(world, scene.owner, UpdateAt(10.0), UpdateAt(50.0), grass).IsReady());
    UpdateModulation modulation;
    TerrainSplineUpdateOutcome outcome;
    REQUIRE(UpdateRun(scene, modulation, outcome));
    scene.Subsystem().FinishSplineUpdate(OpsTerrainGuid());

    TerrainLayerOpsStack stack;
    REQUIRE(TerrainLayerOpsRead(world, scene.owner, stack));
    TerrainDiscardChangeSink sink;
    auto moved = TerrainMoveWeightPlanes(world, stack, OpsGrass, OpsRock, sink, "test");
    REQUIRE(moved);
    CHECK(!moved.Value());
    CHECK(scene.Subsystem().SplineRequest(OpsTerrainGuid()) != 0);
    const TerrainEditLayerData layer = scene.Entry(scene.component, OpsSplines);
    CHECK(OpsHasWeights(layer, OpsGrass));
    CHECK(!OpsHasWeights(layer, OpsRock));
}

// 요청은 지형마다 하나고, 요청할 때마다 번호가 달라진다. spline component가 생기거나 없어지면
// 스스로 요청하고, spline이 있는 지형은 색인에 들어올 때도 요청한다. 재저장 목록에는 등록된 proxy만
// 한 번 든다.
TEST(Terrain_SplineUpdateRequests) {
    OpsScene scene;
    REQUIRE(scene.ready);
    World& world = scene.GetWorld();
    TerrainWorldSubsystem& subsystem = scene.Subsystem();
    const Guid terrain = OpsTerrainGuid();
    CHECK(subsystem.SplineRequest(terrain) == 0);
    CHECK(!subsystem.RequestSplineUpdate(OpsMissingGuid()));
    CHECK(subsystem.SplineRequest(OpsMissingGuid()) == 0);
    REQUIRE(subsystem.RequestSplineUpdate(terrain));
    const uint64 first = subsystem.SplineRequest(terrain);
    CHECK(first != 0);
    subsystem.RequestAllSplineUpdates();
    CHECK(subsystem.SplineRequest(terrain) > first);
    subsystem.FinishSplineUpdate(terrain);
    CHECK(subsystem.SplineRequest(terrain) == 0);
    // spline과 함께 놓은 지형은 component가 지형보다 먼저 등록된다.
    for (const bool hasSplines : {false, true}) {
        const Guid other{0x73706c696e650000ull, hasSplines ? 2ull : 1ull};
        auto spawned = world.SpawnActorDeferred<rocks::Terrain>(SpawnParams{});
        REQUIRE(spawned);
        REQUIRE(world.With<TerrainProxy>(spawned.Value(), [&](TerrainProxy& proxy) noexcept {
            proxy.terrainGuid = other;
            proxy.componentSizeQuads = OpsQuads;
            proxy.subsectionSizeQuads = OpsQuads;
            proxy.numSubsections = 1;
        }));
        REQUIRE(!hasSplines || world.AddComponent<TerrainSplinesComponent>(spawned.Value()));
        REQUIRE(world.FinishSpawning(spawned.Value()));
        CHECK(subsystem.FindInfo(other) != nullptr);
        CHECK((subsystem.SplineRequest(other) != 0) == hasSplines);
    }

    auto added = world.AddComponent<TerrainSplinesComponent>(scene.owner);
    REQUIRE(added);
    CHECK(subsystem.SplineRequest(terrain) != 0);
    subsystem.FinishSplineUpdate(terrain);
    REQUIRE(world.DestroyComponent(added.Value()));
    // 파괴는 프레임 끝에 정리된다.
    REQUIRE(world.Tick(1.0 / 60.0));
    CHECK(subsystem.SplineRequest(terrain) != 0);

    CHECK(subsystem.ClearModifiedProxies(terrain));
    CHECK(!subsystem.NoteProxyModified(terrain, scene.component));
    CHECK(subsystem.NoteProxyModified(terrain, scene.owner));
    CHECK(subsystem.NoteProxyModified(terrain, scene.owner));
    const TerrainInfo* info = subsystem.FindInfo(terrain);
    REQUIRE(info != nullptr);
    CHECK(info->ModifiedProxies().Size() == 1);
}

} // namespace rocks::test::terrain_spline_layer_update_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
