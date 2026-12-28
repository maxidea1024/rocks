// 병합 처리기의 렌더 자료 시험이다(Docs/Design/Terrain 3.10.3절 TN4c·3.10.5절): 병합할 것이 없는
// 지형도 첫 Tick에 그려지고, 편집 한 번은 바뀐 component만 갱신하며, 필드 undo와 region 전파가 값을
// 다시 보내고, 실패한 처리는 프레임마다 되풀이하지 않는다.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <EditorBackend/Transactions/TransactionScope.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <Object/TypeLease.h>
#include <Terrain/Render/TerrainRenderTexture.h>
#include <TerrainEditor/TerrainEditorMerge.h>
#include <TerrainTools/Edit/TerrainDiscardChangeSink.h>
#include <TestSupport/Test.h>

#include "../../../Runtime/Terrain/Tests/TerrainRenderSendTestSupport.h"
#include "TerrainEditorTestSupport.h"

namespace rocks::test::terrain_editor::merge_render_tests_file {

using editor::TransactionScope;
using terrain_render_send::SendCall;
using terrain_render_send::SendFakeScene;
using terrain_render_send::SendStep;

namespace {

constexpr uint16 RenderFirstBrushHeight = 36000;
constexpr uint16 RenderBrushHeight = 40000;
constexpr IntVec2 RenderOwnerBase{0, 0};
constexpr IntVec2 RenderRegionBase{OpsQuads, 0};

// 콘솔 설정을 등록한 문맥이다(EditorScene보다 먼저 만든다).
struct RenderSettings {
    RenderSettings() noexcept : fixture(test::config::DevelopmentRules()) {
        config::ConfigContext& context = fixture.Context();
        ready = terrain::RegisterTerrainConsoleSettings(context).IsOk() && context.Sync().IsOk() &&
                context.CompleteStartup().IsOk();
    }

    test::config::ConfigFixture fixture;
    bool ready = false;
};

// 주인과 region에 component 하나씩 있는 지형과 연결된 가짜 렌더 장면이다.
struct RenderEditor {
    RenderEditor() noexcept : editor(OpsLayerCount, false, true, &settings.fixture.Context()) {
        ready = settings.ready && editor.ready &&
                editor.GetWorld().SetRenderTerrainScene(&scene).IsOk();
        scene.Connect();
    }

    bool Tick(TerrainEditorMerge& merge) noexcept {
        merge.Tick();
        return editor.GetWorld().Tick(SendStep).IsOk();
    }

    // int32 필드를 Transaction 안에서 바꾼다.
    bool EditInt(TypeId type, ObjectHandle target, const char* name, int64 number) noexcept {
        World& world = editor.GetWorld();
        auto lease = world.Objects().Types().Acquire(type);
        PropertyPathBuffer path;
        if (!lease || !ParsePropertyPath(lease.Value(), StringView(name), path)) {
            return false;
        }

        FieldValue value(editor.allocator);
        value.kind = ValueKind::Int32;
        value.signedInteger = number;
        const ObjectHandle targets[] = {target};
        TransactionScope scope(editor.History(), "Edit Terrain");
        return EditField(world.Objects(), world.Access(), targets, path.View(), value,
                         EditChangeKind::Committed, EditOrigin::User)
            .IsOk();
    }

    SendFakeScene scene;
    RenderSettings settings;
    EditorScene editor;
    bool ready = false;
};

} // namespace

TEST(TerrainEditor_MergeRenderDataAfterOpenAndBrush) {
    RenderEditor rig;
    REQUIRE(rig.ready);
    OpsScene& scene = rig.editor.scene;
    World& world = rig.editor.GetWorld();
    OpsNoPaintLayers paint;
    TerrainEditorMerge merge(world, rig.editor.History(), paint, TerrainTestCollision(),
                             TerrainTestSplineModulation(), TerrainTestSplineMeshes());
    REQUIRE(merge.Attach());

    // 병합 예약은 없지만 첫 Tick이 두 proxy의 자료를 만든다.
    CHECK(!scene.HasMerge());
    REQUIRE(rig.Tick(merge));
    CHECK(rig.scene.componentCount == 2 && rig.scene.textureCount == 2);
    usize from = rig.scene.callCount;
    REQUIRE(rig.Tick(merge));
    CHECK(rig.scene.callCount == from);

    // 첫 붓은 기본 법선인 이웃의 경계도 바꾼다. 둘째 붓은 region 안쪽만 바꾸므로 region
    // component만 텍스처 사각형을 올린다.
    TerrainDiscardChangeSink sink;
    TerrainVertexRect rect;
    rect.min = IntVec2(OpsQuads + OpsQuads / 2, OpsQuads / 2);
    rect.max = rect.min;
    const uint16 heights[] = {RenderFirstBrushHeight, RenderBrushHeight};
    for (const uint16 height : heights) {
        from = rig.scene.callCount;
        REQUIRE(rig.editor.WriteHeights(sink, OpsUpper, rect, height));
        REQUIRE(scene.Subsystem().RequestMerge(OpsTerrainGuid(), scene.regionComponent,
                                               TerrainMergeKind::Heightmap));
        auto unrecorded = rig.editor.History().BeginUnrecorded();
        REQUIRE(unrecorded);
        REQUIRE(merge.ProcessPending());
    }

    const SendFakeScene::Item* region = rig.scene.Find(RenderRegionBase);
    REQUIRE(region != nullptr);
    CHECK(region->desc.localBounds.extent.z > 0.0);
    CHECK(rig.scene.Count(SendCall::AddTexture, from) == 0);
    CHECK(rig.scene.Count(SendCall::AddComponent, from) == 0);
    // 경계 필드 쓰기(AfterEdit)와 새 상자가 한 번씩 보낸다.
    CHECK(rig.scene.Count(SendCall::UpdateComponent, from) == 2);
    // 바뀐 mip마다 한 번씩만 올리고, 렌더 쪽 내용은 CPU 사슬과 같다.
    REQUIRE(
        world.With<TerrainComponent>(scene.regionComponent, [&](TerrainComponent& value) noexcept {
            const TerrainRenderTexture& texture = *value.HeightmapSlot().heightmap;
            const usize uploads = rig.scene.Count(SendCall::UpdateRegion, from);
            CHECK(uploads > 0 && uploads <= static_cast<usize>(texture.MipCount()));
            CHECK(rig.scene.HasContentOf(texture));
        }));
    CHECK(rig.editor.EditorErrors() == 0 && scene.logs.ToolErrors() == 0);
    merge.Detach();
    REQUIRE(world.Shutdown());
}

TEST(TerrainEditor_MergeRenderResendsAfterUndoAndRegionSync) {
    RenderEditor rig;
    REQUIRE(rig.ready);
    OpsScene& scene = rig.editor.scene;
    World& world = rig.editor.GetWorld();
    OpsNoPaintLayers paint;
    TerrainEditorMerge merge(world, rig.editor.History(), paint, TerrainTestCollision(),
                             TerrainTestSplineModulation(), TerrainTestSplineMeshes());
    REQUIRE(merge.Attach());
    REQUIRE(rig.Tick(merge));

    REQUIRE(rig.EditInt(ObjectTypeIdOf<TerrainComponent>(), scene.component, "forcedLod", 1));
    REQUIRE(rig.scene.Find(RenderOwnerBase) != nullptr);
    CHECK(rig.scene.Find(RenderOwnerBase)->desc.forcedLod == 1);
    REQUIRE(rig.editor.History().Undo());
    CHECK(rig.scene.Find(RenderOwnerBase)->desc.forcedLod == -1);

    // 주인의 상속 값은 닫기 직전에 region으로 전파되어 region component까지 간다(2.7절 TN2d6).
    REQUIRE(rig.EditInt(ObjectTypeIdOf<Terrain>(), scene.owner, "maxLodLevel", 0));
    REQUIRE(rig.scene.Find(RenderRegionBase) != nullptr);
    CHECK(rig.scene.Find(RenderRegionBase)->desc.lastLodIndex == 0);
    CHECK(rig.scene.Count(SendCall::RemoveComponent) == 0);
    merge.Detach();
    REQUIRE(world.Shutdown());
}

// 새 layer를 칠하면 배치를 쓰고 weightmap을 만들어 붙인다. 같은 layer를 더 칠하면 텍스처의 내용만
// 올리고 component는 다시 보내지 않는다(14.7.2절).
TEST(TerrainEditor_MergeRenderPaintsWeightmaps) {
    RenderEditor rig;
    REQUIRE(rig.ready);
    OpsScene& scene = rig.editor.scene;
    World& world = rig.editor.GetWorld();
    OpsPaintTable paint;
    TerrainEditorMerge merge(world, rig.editor.History(), paint, TerrainTestCollision(),
                             TerrainTestSplineModulation(), TerrainTestSplineMeshes());
    REQUIRE(merge.Attach());
    REQUIRE(rig.Tick(merge));
    REQUIRE(rig.scene.componentCount == 2 && rig.scene.textureCount == 2);

    TerrainDiscardChangeSink sink;
    TerrainVertexRect rect;
    rect.min = IntVec2(OpsQuads + OpsQuads / 2, OpsQuads / 2);
    rect.max = rect.min;
    const uint8 strokes[] = {OpsRockWeight, OpsGrassWeight};
    usize from = 0;
    for (const uint8 weight : strokes) {
        from = rig.scene.callCount;
        REQUIRE(rig.editor.WriteWeights(sink, OpsUpper, OpsGrass, rect, weight));
        REQUIRE(scene.Subsystem().RequestMerge(OpsTerrainGuid(), scene.regionComponent,
                                               TerrainMergeKind::Weightmap));
        auto unrecorded = rig.editor.History().BeginUnrecorded();
        REQUIRE(unrecorded);
        REQUIRE(merge.ProcessPending());
        if (weight == strokes[0]) {
            CHECK(rig.scene.Count(SendCall::AddTexture, from) == 1);
            CHECK(rig.scene.textureCount == 3);
        }
    }

    CHECK(rig.scene.Count(SendCall::AddTexture, from) == 0);
    CHECK(rig.scene.Count(SendCall::UpdateComponent, from) == 0);
    CHECK(rig.scene.Count(SendCall::RemoveComponent) == 0);
    REQUIRE(
        world.With<TerrainComponent>(scene.regionComponent, [&](TerrainComponent& value) noexcept {
            REQUIRE(value.Weightmaps() && value.Weightmaps()->textures.Size() == 1);
            const TerrainRenderTexture& texture = *value.Weightmaps()->textures[0];
            const usize uploads = rig.scene.Count(SendCall::UpdateRegion, from);
            CHECK(uploads > 0 && uploads <= static_cast<usize>(texture.MipCount()));
            CHECK(rig.scene.HasContentOf(texture));
        }));

    // 바뀐 weight가 없으면 올리지 않는다.
    REQUIRE(rig.Tick(merge));
    from = rig.scene.callCount;
    REQUIRE(scene.Subsystem().RequestRenderWeightmap(OpsTerrainGuid(), scene.regionComponent));
    REQUIRE(rig.Tick(merge));
    CHECK(rig.scene.callCount == from && !scene.Subsystem().HasRenderRequests(OpsTerrainGuid()));

    // 올리기가 실패하면 예약이 남고, 다시 처리하면 이어 간다.
    REQUIRE(
        world.With<TerrainComponent>(scene.regionComponent, [](TerrainComponent& value) noexcept {
            uint8& weight = value.EditData()->merged.weights[0].weights[0];
            weight = static_cast<uint8>(weight ^ 0xffu);
        }));
    rig.scene.failRegionMip = 0;
    REQUIRE(scene.Subsystem().RequestRenderWeightmap(OpsTerrainGuid(), scene.regionComponent));
    REQUIRE(rig.Tick(merge));
    CHECK(scene.logs.ToolErrors() == 1 && scene.Subsystem().HasRenderRequests(OpsTerrainGuid()));
    rig.scene.failRegionMip = -1;
    REQUIRE(rig.EditInt(ObjectTypeIdOf<TerrainComponent>(), scene.component, "forcedLod", 0));
    CHECK(!scene.Subsystem().HasRenderRequests(OpsTerrainGuid()));
    CHECK(rig.editor.EditorErrors() == 0 && scene.logs.ToolErrors() == 1);
    merge.Detach();
    REQUIRE(world.Shutdown());
}

// 올리기가 실패하면 예약이 남고 프레임마다 다시 하지 않는다. 다음 Transaction 닫기가 다시 한다.
TEST(TerrainEditor_MergeRenderFailureWaits) {
    RenderEditor rig;
    REQUIRE(rig.ready);
    OpsScene& scene = rig.editor.scene;
    World& world = rig.editor.GetWorld();
    TerrainWorldSubsystem& subsystem = scene.Subsystem();
    OpsNoPaintLayers paint;
    TerrainEditorMerge merge(world, rig.editor.History(), paint, TerrainTestCollision(),
                             TerrainTestSplineModulation(), TerrainTestSplineMeshes());
    REQUIRE(merge.Attach());
    REQUIRE(rig.Tick(merge));

    REQUIRE(world.With<TerrainComponent>(scene.component, [](TerrainComponent& value) noexcept {
        uint16& height = value.EditData()->merged.heights[0];
        height = static_cast<uint16>(height ^ 0xffu);
    }));
    rig.scene.failRegionMip = 0;
    REQUIRE(subsystem.RequestRenderHeightmap(OpsTerrainGuid(), scene.component));
    REQUIRE(rig.Tick(merge) && rig.Tick(merge) && rig.Tick(merge));
    CHECK(scene.logs.ToolErrors() == 1 && subsystem.HasRenderRequests(OpsTerrainGuid()));

    rig.scene.failRegionMip = -1;
    REQUIRE(rig.EditInt(ObjectTypeIdOf<TerrainComponent>(), scene.component, "forcedLod", 0));
    CHECK(!subsystem.HasRenderRequests(OpsTerrainGuid()));
    CHECK(scene.logs.ToolErrors() == 1);
    merge.Detach();
    REQUIRE(world.Shutdown());
}

} // namespace rocks::test::terrain_editor::merge_render_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
