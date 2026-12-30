#include "IndirectMeshTestSupport.h"
#include "RuntimeMaterialTestSupport.h"
#include "SceneMeshTestSupport.h"
#include "TextureUseTestSupport.h"

#include <Base/InitializerList.h>
#include <TestSupport/Test.h>

// 보낸 간접 메시가 바뀌는 때의 시험이다(Docs/Design/EngineRuntime 30.9.7절 ML5d): 메시 교체와
// 겹침, 다시 고른 LOD의 실패, 연결을 떼었다 붙이기, 숨김과 강조, 간접 메시만 쓰는 텍스처.
namespace rocks::test {

namespace render_scene_indirect_mesh_change_tests_file {

using namespace rocks::test::indirect_mesh_test_support;
using namespace rocks::test::texture_use_test_support;
using rocks::test::runtime_material_test_support::FirstTexture;
using rocks::test::runtime_material_test_support::ParentAsset;
using rocks::test::runtime_material_test_support::ParentMaterial;
using rocks::test::runtime_material_test_support::SecondTexture;

constexpr AssetId SharedSurfaceTexture{Guid{0x5253494d00000000ull, 2}};
constexpr AssetId IndirectOnlyTexture{Guid{0x5253494d00000000ull, 3}};
constexpr AssetId IndirectEditedTexture{Guid{0x5253494d00000000ull, 4}};
constexpr float TextureDensity = 10.0f;
constexpr StringView TargetSizeSetting = "render.radia.surface_cache.mesh_target_screen_size";

// LOD 2의 둘째 섹션만 IndirectSecondMaterial(IndirectOnlyTexture)을 쓰고, 텍스처 사용을 적는
// 장면이다.
struct IndirectTextureRig : IndirectRig {
    IndirectTextureRig() noexcept : recorded(allocator) {
        densities[0] = densities[1] = DensityOf(TextureDensity);
        resources.sectionUvDensities = Span<const MeshUvDensity>(densities, 2);
        resources.textureUses = &recorded;
        resources.Ensure(MaterialAsset).textures = Span<const AssetId>(&SharedSurfaceTexture, 1);
        resources.Ensure(IndirectSecondMaterial).textures =
            Span<const AssetId>(&IndirectOnlyTexture, 1);
    }

    // 장면이 사라지면서 기록을 뺀다. 기록자보다 먼저 없앤다.
    ~IndirectTextureRig() {
        world.Reset();
        connection.Reset();
        CHECK(recorded.LiveCount() == 0);
    }

    MeshUvDensity densities[2];
    RecordedTextureUses recorded;
};

} // namespace render_scene_indirect_mesh_change_tests_file

using namespace render_scene_indirect_mesh_change_tests_file;

// 데이터가 없는 앞 LOD는 고르지 않는다. 화면의 LOD를 고정하는 설정은 간접 메시를 바꾸지 않는다.
TEST(WorldIntegration_IndirectMeshChoosesAmongLoadedLods) {
    IndirectRig stripped;
    SettingsFixture strippedSettings(stripped.allocator, stripped.types);
    REQUIRE(strippedSettings.ready && strippedSettings.Assign(TargetSizeSetting, "2"));
    REQUIRE(stripped.Open());
    StaticMeshLoadInfo info = stripped.MeshInfo();
    info.firstLodWithData = 1;
    REQUIRE(stripped.ApplyMesh(info) && stripped.Draw());
    REQUIRE(stripped.scene->FindInstanceLod(stripped.instance) == 1u);
    // 그리는 LOD 1과 같은 메시다.
    CHECK(stripped.Sends() && stripped.Users(MeshAsset) == 1);
}

TEST(WorldIntegration_IndirectMeshIgnoresForcedScreenLod) {
    IndirectRig rig;
    SettingsFixture settings(rig.allocator, rig.types);
    REQUIRE(settings.ready && settings.Assign("render.force_lod", "1"));
    REQUIRE(rig.Open() && rig.Draw());
    REQUIRE(rig.scene->FindInstanceLod(rig.instance) == 1u);
    CHECK(rig.Sends() && rig.resources.lastMeshKey.lod == IndirectLod);
    CHECK(rig.Users(MeshAsset) == 2);
}

// LOD가 하나인 메시와 실행 중 만든 메시는 그리는 메시를 찍는다.
TEST(WorldIntegration_IndirectMeshNotWithoutOtherLods) {
    IndirectRig single;
    REQUIRE(single.Open());
    StaticMeshLoadInfo info(single.allocator);
    info.materialSlotCount = 1;
    info.renderLodCount = 1;
    info.bounds = single.MeshInfo().bounds;
    REQUIRE(info.renderSlotMaterials.TryPushBack(MaterialAsset));
    REQUIRE(info.lodScreenSizes.TryPushBack(StaticSizes[0]));
    REQUIRE(single.ApplyMesh(info) && single.Draw());
    CHECK(single.Settles(3) && single.Users(MeshAsset) == 1);

    scene_mesh_test_support::RuntimeMeshScene runtime;
    REQUIRE(runtime.Begin());
    REQUIRE(runtime.SetMesh(scene_mesh_test_support::MakeQuad(10.0f, 10.0f)));
    const RenderSceneViewSource views = [](void*, World&, Span<render::ViewDesc> out) noexcept {
        out[0].id = render::ViewId{SlotHandle{0, 1}};
        out[0].renderSize = IntVec2(100, 100);
        out[0].bufferSize = IntVec2(100, 100);
        out[0].outputSize = IntVec2(100, 100);
        out[0].post.dynamicGlobalIlluminationMethod = render::DynamicGiMethod::Radia;
        return 1u;
    };
    usize adds = 0;
    for (int32 round = 0; round < 4; ++round) {
        SceneRig& rig = runtime.rig;
        (void)rig.arena.Reset();
        REQUIRE(rig.world->Tick(FrameSeconds));
        rig.connection->Update();
        RenderSceneFrame frame;
        REQUIRE(rig.connection->BuildFrame(rig.arena, views, nullptr, frame));
        adds += Changes(frame).adds.Size();
        CHECK(Changes(frame).indirectMeshes.IsEmpty());
        rig.connection->Commit(true);
    }

    CHECK(adds == 1);
}

// Radia를 보여 주는 view는 동적 GI를 끄고 있어도 표면을 읽는다. 경로 추적 view는 읽지 않는다.
TEST(WorldIntegration_IndirectMeshCountsReadingViews) {
    IndirectRig shown;
    shown.gi = render::DynamicGiMethod::None;
    shown.radiaVisualization = render::RadiaVisualization::Scene;
    REQUIRE(shown.Open() && shown.Draw());
    CHECK(shown.Sends() && shown.Users(MeshAsset) == 2);

    IndirectRig traced;
    traced.renderMode = render::RenderMode::PathTracing;
    traced.radiaVisualization = render::RadiaVisualization::Scene;
    REQUIRE(traced.Open() && traced.Draw());
    CHECK(traced.Settles(3) && traced.Users(MeshAsset) == 1);
    traced.renderMode = render::RenderMode::Raster;
    // 이 프레임의 view는 다음 프레임부터 본다.
    REQUIRE(traced.Settles(1));
    CHECK(traced.Sends());
}

// 간접 메시가 올라오는 사이에 그리는 LOD가 바뀌어도 이어서 기다렸다가 한 번 보낸다.
TEST(WorldIntegration_IndirectMeshLoadsAcrossMeshSwap) {
    IndirectRig rig;
    rig.resources.waitingLod = IndirectLod;
    REQUIRE(rig.Open() && rig.Draw());
    REQUIRE(rig.MoveCamera(StaticDistances[1]) && rig.SwitchesTo(1));
    REQUIRE(rig.Settles(2));
    rig.resources.waitingLod = NumericLimits<uint32>::Max();
    REQUIRE(rig.Sends() && rig.Users(MeshAsset) == 2);

    // 보낸 것은 LOD 2의 메시다.
    REQUIRE(rig.MoveCamera(StaticDistances[2]) && rig.RequestsPrepare());
    RenderSceneFrame frame;
    REQUIRE(rig.ViewFrame(frame));
    REQUIRE(Swaps(frame));
    CHECK(Changes(frame).meshUpdates[0].mesh == rig.mesh);
    CHECK(Changes(frame).indirectMeshes.IsEmpty());
    rig.connection->Commit(true);
    CHECK(rig.Settles(2) && rig.Users(MeshAsset) == 1);
}

// 메시 교체와 같은 packet에 실린 간접 메시도 행에 남는다. packet이 거부되면 둘 다 다시 싣는다.
TEST(WorldIntegration_IndirectMeshSentWithMeshSwap) {
    for (const bool accepted : {true, false}) {
        IndirectRig rig;
        rig.resources.waitingLod = IndirectLod;
        REQUIRE(rig.Open() && rig.Draw());
        REQUIRE(rig.MoveCamera(StaticDistances[1]) && rig.RequestsPrepare());
        rig.resources.waitingLod = NumericLimits<uint32>::Max();
        RenderSceneFrame frame;
        REQUIRE(rig.ViewFrame(frame));
        REQUIRE(Swaps(frame) && Changes(frame).meshUpdates[0].id == rig.instance);
        // 실은 행은 교체하는 그 행이다.
        REQUIRE(rig.Takes(frame));
        rig.connection->Commit(accepted);
        if (!accepted) {
            CHECK(rig.scene->FindInstanceLod(rig.instance) == 0u);
            REQUIRE(rig.ViewFrame(frame));
            REQUIRE(Swaps(frame) && rig.Takes(frame));
            rig.connection->Commit(true);
        }

        CHECK(rig.scene->FindInstanceLod(rig.instance) == 1u);
        CHECK(rig.Settles(2) && rig.Users(MeshAsset) == 2);
        // 새 프리미티브가 보낸 것을 알고 있으므로 필요 없어지면 지운다. 고정 LOD 번호 2는 LOD
        // 1이다.
        REQUIRE(rig.Static(
            [](StaticMeshComponent& mesh) noexcept { return mesh.SetForcedLodModel(2).IsOk(); }));
        CHECK(rig.Clears() && rig.Users(MeshAsset) == 1);
    }
}

// 다시 고른 LOD가 실패하면 앞에 보낸 것을 지워 그리는 메시를 찍게 한다.
TEST(WorldIntegration_IndirectMeshClearsWhenNextLodFails) {
    IndirectRig rig;
    SettingsFixture settings(rig.allocator, rig.types);
    REQUIRE(settings.ready && rig.Show());
    rig.resources.waitingLod = 1;
    rig.resources.waitingLodFailed = true;
    REQUIRE(settings.Assign(TargetSizeSetting, "0.4"));
    CHECK(rig.Clears());
    REQUIRE(settings.Assign(TargetSizeSetting, "0.15"));
    CHECK(rig.Sends() && rig.resources.lastMeshKey.lod == IndirectLod);
}

// 다시 고른 LOD를 올리는 동안에는 앞에 보낸 것이 남는다.
TEST(WorldIntegration_IndirectMeshKeepsFormerWhileNextLoads) {
    IndirectRig rig;
    SettingsFixture settings(rig.allocator, rig.types);
    REQUIRE(settings.ready && rig.Show());
    const render::RenderMeshId coarse = rig.mesh;
    rig.resources.waitingLod = 1;
    REQUIRE(settings.Assign(TargetSizeSetting, "0.4"));
    REQUIRE(rig.Settles(3));
    CHECK(rig.Users(MeshAsset) == 3);
    rig.resources.waitingLod = NumericLimits<uint32>::Max();
    CHECK(rig.Sends() && rig.mesh != coarse && rig.Users(MeshAsset) == 2);
}

// 연결을 떼면 잡은 것을 모두 놓고, 다시 붙이면 새 인스턴스에 다시 보낸다.
TEST(WorldIntegration_IndirectMeshSurvivesReattach) {
    IndirectRig rig;
    REQUIRE(rig.Show());
    REQUIRE(rig.scene->AttachConnection(nullptr));
    RenderSceneFrame frame;
    // 연결은 다음 프레임에 메시와 머티리얼의 제거를 보내고 놓는다.
    REQUIRE(rig.ViewFrame(frame) && Accept(rig));
    CHECK(rig.Users(MeshAsset) == 0 && rig.Users(MaterialAsset) == 0);

    REQUIRE(rig.scene->AttachConnection(rig.connection.Get()));
    REQUIRE(rig.Draw());
    CHECK(rig.Sends() && rig.resources.lastMeshKey.lod == IndirectLod);
    CHECK(rig.Users(MeshAsset) == 2);
}

// 보낸 것을 다른 LOD로 바꾸는 프레임의 어느 할당이 실패해도 앞에 보낸 것을 지우지 않는다. 지우면
// 카드를 두 번 다시 찍는다.
TEST(WorldIntegration_IndirectMeshReplacementSurvivesAllocationFailure) {
    uint64 attempt = 1;
    for (bool failed = true; failed && attempt < MaxFailedAttempts; ++attempt) {
        IndirectRig rig;
        SettingsFixture settings(rig.allocator, rig.types);
        REQUIRE(settings.ready && rig.Show());
        const render::RenderMeshId coarse = rig.mesh;
        REQUIRE(settings.Assign(TargetSizeSetting, "0.4"));
        usize sent = 0;
        const auto count = [&](const RenderSceneFrame& frame) noexcept {
            CHECK(KeepsInstances(frame));
            for (const render::RenderInstanceIndirectMesh& update : Changes(frame).indirectMeshes) {
                CHECK(!update.mesh.IsNull() && update.mesh != coarse);
                ++sent;
            }
        };
        RenderSceneFrame frame;
        failed = rig.FailingFrame(attempt, frame);
        if (!frame.packets.IsEmpty()) {
            count(frame);
        }

        for (int32 round = 0; round < RecoveryFrames; ++round) {
            REQUIRE(rig.ViewFrame(frame));
            count(frame);
            rig.connection->Commit(true);
        }

        CHECK(sent == 1 && rig.Users(MeshAsset) == 2);
        REQUIRE(rig.world->DestroyComponent(rig.component));
        REQUIRE(rig.Run(3));
        CHECK(rig.Users(MeshAsset) == 0 && rig.Users(MaterialAsset) == 0);
    }

    CHECK(attempt > 2 && attempt < MaxFailedAttempts);
}

// 숨길 섹션이 달라질 때만 다시 보낸다. 강조와, 다른 LOD의 섹션 번호는 카드를 바꾸지 않는다.
TEST(WorldIntegration_IndirectMeshIgnoresHighlights) {
    IndirectRig rig;
    REQUIRE(rig.OpenWithTwoSections(MaterialRenderState::Ready) && rig.Sends());
    constexpr uint32 HiddenSections[] = {1};
    EditorSectionView otherLod;
    otherLod.lod = 0;
    otherLod.hiddenSections = Span<const uint32>(HiddenSections, 1);
    rig.scene->SetEditorSections(rig.component, otherLod);
    CHECK(rig.Settles(2));

    EditorSectionView view;
    view.selectedMaterial = 1;
    rig.scene->SetEditorSections(rig.component, view);
    CHECK(rig.Settles(2));

    // 강조와 함께 숨기면 숨김만 싣는다.
    view.isolatedMaterial = 1;
    rig.scene->SetEditorSections(rig.component, view);
    RenderSceneFrame frame;
    REQUIRE(rig.ViewFrame(frame));
    REQUIRE(rig.Takes(frame) && Changes(frame).indirectMeshes[0].sectionStates.Size() == 2);
    CHECK(Changes(frame).indirectMeshes[0].sectionStates[0] == render::RenderSectionHidden);
    CHECK(Changes(frame).indirectMeshes[0].sectionStates[1] == 0);
    rig.connection->Commit(true);
    CHECK(rig.Settles(2));

    view.selectedMaterial = 0;
    rig.scene->SetEditorSections(rig.component, view);
    CHECK(rig.Settles(2));

    // 숨김을 풀면 강조가 남아 있어도 다시 보낸다.
    view.isolatedMaterial = -1;
    rig.scene->SetEditorSections(rig.component, view);
    REQUIRE(rig.ViewFrame(frame));
    REQUIRE(rig.Takes(frame));
    CHECK(Changes(frame).indirectMeshes[0].sectionStates.IsEmpty());
    rig.connection->Commit(true);
    CHECK(rig.Settles(2));
}

// 간접 메시만 쓰는 텍스처도 적는다. 머티리얼의 새 판을 따라가고, 렌더러가 간접 메시를 놓으면 뺀다.
TEST(WorldIntegration_IndirectMeshRecordsTextureUses) {
    IndirectTextureRig rig;
    REQUIRE(rig.OpenWithTwoSections(MaterialRenderState::Ready));
    REQUIRE(rig.recorded.LiveCount() == 1);
    CHECK(rig.recorded.Measures(SharedSurfaceTexture, TextureDensity));
    CHECK(rig.recorded.UseOf(IndirectOnlyTexture) == nullptr);
    REQUIRE(rig.Sends());
    REQUIRE(rig.recorded.LiveCount() == 1);
    CHECK(rig.recorded.Measures(IndirectOnlyTexture, TextureDensity));
    CHECK(rig.recorded.Measures(SharedSurfaceTexture, TextureDensity));

    // 바뀐 것이 없으면 다시 적지 않는다.
    rig.recorded.ClearCounts();
    REQUIRE(rig.Settles(2));
    CHECK(rig.recorded.sets == 0 && rig.recorded.adds == 0);

    FakeResources::Entry& second = rig.resources.Ensure(IndirectSecondMaterial);
    second.textures = Span<const AssetId>(&IndirectEditedTexture, 1);
    rig.resources.listedMaterials[0] = IndirectSecondMaterial;
    REQUIRE(rig.Settles(1));
    CHECK(rig.recorded.Measures(IndirectEditedTexture, TextureDensity));
    CHECK(rig.recorded.UseOf(IndirectOnlyTexture) == nullptr);

    second.textures = Span<const AssetId>(&IndirectOnlyTexture, 1);
    rig.resources.refilledMaterials[0] = IndirectSecondMaterial;
    REQUIRE(rig.Settles(1));
    CHECK(rig.recorded.Measures(IndirectOnlyTexture, TextureDensity));

    rig.gi = render::DynamicGiMethod::None;
    REQUIRE(rig.Settles(IndirectKeepFrames));
    CHECK(rig.recorded.UseOf(IndirectOnlyTexture) != nullptr);
    REQUIRE(rig.Clears());
    CHECK(rig.recorded.UseOf(IndirectOnlyTexture) == nullptr);
    CHECK(rig.recorded.Measures(SharedSurfaceTexture, TextureDensity));
}

// 간접 메시만 쓰는 런타임 머티리얼의 텍스처를 바꾸면 바꾼 것을 적는다.
TEST(WorldIntegration_IndirectMeshFollowsRuntimeTextures) {
    IndirectTextureRig rig;
    ParentMaterial parent(rig.allocator);
    REQUIRE(parent.ready);
    parent.Install(rig.resources);
    rig.resources.Ensure(ParentAsset).state = MaterialRenderState::Ready;
    for (const AssetId texture : {FirstTexture, SecondTexture}) {
        FakeResources::Entry& entry = rig.resources.Ensure(texture);
        entry.textureState = TextureRenderState::Ready;
        entry.dimension = graphics::TextureDimension::Texture2D;
        entry.textureWidth = entry.textureHeight = 64;
    }

    REQUIRE(rig.OpenWithTwoSections(MaterialRenderState::Ready));
    RuntimeMaterialStore& store = rig.scene->RuntimeMaterials();
    auto made = store.Create(ParentAsset);
    REQUIRE(made);
    const RuntimeMaterialId id = made.Value();
    REQUIRE(store.SetTexture(id, parent.Named("Weights"), RuntimeMaterialTexture(FirstTexture)));
    REQUIRE(rig.Static([id](StaticMeshComponent& mesh) noexcept {
        return mesh.SetRuntimeMaterial(1, id).IsOk();
    }));
    REQUIRE(rig.Run(3));
    REQUIRE(rig.recorded.LiveCount() == 1);
    CHECK(rig.recorded.Measures(FirstTexture, TextureDensity));

    REQUIRE(store.SetTexture(id, parent.Named("Weights"), RuntimeMaterialTexture(SecondTexture)));
    REQUIRE(rig.Run(2));
    CHECK(rig.recorded.Measures(SecondTexture, TextureDensity));
    CHECK(rig.recorded.UseOf(FirstTexture) == nullptr);
}

} // namespace rocks::test
