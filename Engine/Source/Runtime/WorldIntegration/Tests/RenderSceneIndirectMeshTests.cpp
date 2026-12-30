#include "MeshLodTestSupport.h"

#include <Base/InitializerList.h>
#include <TestSupport/Test.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>
#include <WorldIntegration/Components/SplineMeshComponent.generated.h>
#include <WorldIntegration/Components/SplineMeshComponent.h>

// 간접 조명이 표면을 읽을 때 그릴 LOD를 따로 보내는 시험이다(Docs/Design/EngineRuntime 30.9.7절
// ML5d). 시험 메시의 문턱은 1·0.5·0.25이고 기본 목표는 0.15이므로 LOD 2를 보낸다.
namespace rocks::test {

namespace render_scene_indirect_mesh_tests_file {

using namespace rocks::test::mesh_lod_test_support;

constexpr AssetId IndirectSecondMaterial{Guid{0x5253494d00000000ull, 1}};
constexpr uint32 IndirectLod = 2;
// 읽는 view가 없어진 뒤 쥐고 있는 Prepare 수다.
constexpr int32 KeepFrames = 120;

// Radia를 쓰는 view가 있고 정적 메시 하나를 그리는 장면이다.
struct IndirectRig : LodRig {
    IndirectRig() noexcept {
        gi = render::DynamicGiMethod::Radia;
    }

    // 메시를 놓고 LOD 0을 그린다. 장면은 앞 프레임의 view를 보므로 간접 메시는 다음 프레임에 온다.
    template <class T = StaticMeshComponent>
    bool Open() noexcept {
        Look(StaticDistances[0]);
        ObjectHandle actor;
        if (!Begin()) {
            return false;
        }

        resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
        component = AddMeshTo<T>(*world, actor, MaterialAsset);
        return !component.IsNull() && ApplyMesh(MeshInfo());
    }

    bool Draw() noexcept {
        RenderSceneFrame frame;
        if (!ViewFrame(frame) || Changes(frame).adds.Size() != 1 ||
            !Changes(frame).indirectMeshes.IsEmpty()) {
            return false;
        }

        instance = Changes(frame).adds[0].id;
        connection->Commit(true);
        return true;
    }

    bool Show() noexcept {
        return Open() && Draw() && Sends() && resources.lastMeshKey.lod == IndirectLod;
    }

    // 섹션이 둘인 LOD 2와 머티리얼 슬롯 둘을 가진 메시다.
    bool OpenWithTwoSections(MaterialRenderState second) noexcept {
        resources.twoSectionLod = IndirectLod;
        resources.Ensure(IndirectSecondMaterial).state = second;
        StaticMeshLoadInfo info = MeshInfo();
        info.materialSlotCount = 2;
        return Open() && info.renderSlotMaterials.TryPushBack(IndirectSecondMaterial).IsOk() &&
               ApplyMesh(info) && Draw();
    }

    // frame이 이 인스턴스의 간접 메시 하나를 싣는가다. 실은 것을 적어 둔다.
    bool Takes(const RenderSceneFrame& frame) noexcept {
        const Span<const render::RenderInstanceIndirectMesh> updates =
            Changes(frame).indirectMeshes;
        if (updates.Size() != 1 || updates[0].id != instance || updates[0].mesh.IsNull()) {
            return false;
        }

        mesh = updates[0].mesh;
        material = updates[0].sectionMaterials.IsEmpty() ? render::RenderMaterialId{}
                                                         : updates[0].sectionMaterials[0];
        return !material.IsNull();
    }

    // 다음 프레임이 인스턴스는 그대로 두고 간접 메시만 보내는가다.
    bool Sends() noexcept {
        RenderSceneFrame frame;
        const bool sent = ViewFrame(frame) && KeepsInstances(frame) && Takes(frame);
        connection->Commit(true);
        return sent && Settles(2);
    }

    // 다음 프레임이 보낸 것을 지우는가다.
    bool Clears() noexcept {
        RenderSceneFrame frame;
        const bool cleared = ViewFrame(frame) && KeepsInstances(frame) &&
                             Changes(frame).indirectMeshes.Size() == 1 &&
                             Changes(frame).indirectMeshes[0].id == instance &&
                             Changes(frame).indirectMeshes[0].mesh.IsNull();
        connection->Commit(true);
        return cleared && Settles(2);
    }

    // 인스턴스도 간접 메시도 보내지 않는 프레임이 count번 이어지는가다.
    bool Settles(int32 count) noexcept {
        for (int32 round = 0; round < count; ++round) {
            RenderSceneFrame frame;
            const bool kept = ViewFrame(frame) && KeepsInstances(frame) &&
                              Changes(frame).indirectMeshes.IsEmpty();
            connection->Commit(true);
            if (!kept) {
                return false;
            }
        }

        return true;
    }

    render::RenderInstanceId instance;
    render::RenderMeshId mesh;
    render::RenderMaterialId material;
};

} // namespace render_scene_indirect_mesh_tests_file

using namespace render_scene_indirect_mesh_tests_file;

// 카메라가 LOD를 바꿔도 다시 보내지 않는다. 그리는 LOD와 같아져도 그대로 둔다.
TEST(WorldIntegration_IndirectMeshSurvivesMeshSwaps) {
    IndirectRig rig;
    REQUIRE(rig.Show());
    CHECK(rig.Users(MeshAsset) == 2);
    for (const uint32 lod : {1u, 2u, 0u}) {
        REQUIRE(rig.MoveCamera(StaticDistances[lod]) && rig.RequestsPrepare());
        RenderSceneFrame frame;
        REQUIRE(rig.ViewFrame(frame));
        REQUIRE(Swaps(frame) && Changes(frame).meshUpdates[0].id == rig.instance);
        CHECK(Changes(frame).indirectMeshes.IsEmpty());
        CHECK((Changes(frame).meshUpdates[0].mesh == rig.mesh) == (lod == IndirectLod));
        rig.connection->Commit(true);
        CHECK(rig.Settles(2));
        CHECK(rig.Users(MeshAsset) == (lod == IndirectLod ? 1 : 2));
    }

    REQUIRE(rig.world->DestroyComponent(rig.component));
    REQUIRE(rig.Run(3));
    CHECK(rig.Users(MeshAsset) == 0 && rig.Users(MaterialAsset) == 0);
}

// 인스턴스 묶음과 스플라인 메시도 보낸다.
TEST(WorldIntegration_IndirectMeshForEveryStaticKind) {
    IndirectRig group;
    REQUIRE(group.Open<InstancedStaticMeshComponent>());
    REQUIRE(IsTrue(group.world->With<InstancedStaticMeshComponent>(
        group.component, [](InstancedStaticMeshComponent& mesh) noexcept {
            return mesh.AddInstance(Transform{}).IsOk();
        })));
    CHECK(group.Draw() && group.Sends() && group.resources.lastMeshKey.lod == IndirectLod);

    IndirectRig spline;
    REQUIRE(spline.Open<SplineMeshComponent>());
    CHECK(spline.Draw() && spline.Sends() && spline.resources.lastMeshKey.lod == IndirectLod);
}

// 스킨 메시에는 없다(ERD275).
TEST(WorldIntegration_IndirectMeshNotForSkinnedMeshes) {
    SkinnedLodRig rig;
    rig.gi = render::DynamicGiMethod::Radia;
    REQUIRE(rig.ShowSkinned());
    for (int32 round = 0; round < 3; ++round) {
        RenderSceneFrame frame;
        REQUIRE(rig.ViewFrame(frame));
        CHECK(Changes(frame).indirectMeshes.IsEmpty());
        rig.connection->Commit(true);
    }

    CHECK(rig.Users(HeroAsset) == 1);
}

// LOD를 고정했거나, Polyte가 있거나, 그릴 LOD가 하나면 보내지 않는다. 보낸 뒤에 그렇게 되면 지운다.
TEST(WorldIntegration_IndirectMeshOnlyWhereNeeded) {
    enum class Reason : uint8 {
        ForcedLod,
        Polyte,
        LastLodOnly
    };
    for (const Reason reason : {Reason::ForcedLod, Reason::Polyte, Reason::LastLodOnly}) {
        IndirectRig rig;
        REQUIRE(rig.Open());
        StaticMeshLoadInfo info = rig.MeshInfo();
        info.hasPolyte = reason == Reason::Polyte;
        REQUIRE(rig.ApplyMesh(info));
        REQUIRE(rig.Static([&](StaticMeshComponent& mesh) noexcept {
            mesh.SetOverrideMinLod(reason == Reason::LastLodOnly);
            return mesh.SetMinLod(2).IsOk() &&
                   mesh.SetForcedLodModel(reason == Reason::ForcedLod ? 1 : 0).IsOk();
        }));
        REQUIRE(rig.Draw());
        CHECK(rig.Settles(3) && rig.Users(MeshAsset) == 1);
    }

    // 고정 LOD 번호는 1부터다. 그리던 LOD 0이라 인스턴스는 그대로다.
    IndirectRig rig;
    REQUIRE(rig.Show());
    REQUIRE(rig.Static(
        [](StaticMeshComponent& mesh) noexcept { return mesh.SetForcedLodModel(1).IsOk(); }));
    CHECK(rig.Clears() && rig.Users(MeshAsset) == 1);
}

// 간접 조명을 쓰는 view가 있을 때만 올린다. 없어지면 한동안 쥐고 있다가 지운다.
TEST(WorldIntegration_IndirectMeshFollowsTheViews) {
    IndirectRig rig;
    rig.gi = render::DynamicGiMethod::None;
    REQUIRE(rig.Open() && rig.Draw());
    CHECK(rig.Settles(3) && rig.Users(MeshAsset) == 1);

    for (const render::DynamicGiMethod method :
         {render::DynamicGiMethod::Radia, render::DynamicGiMethod::VoxelConeTracing,
          render::DynamicGiMethod::RayTraced}) {
        rig.gi = method;
        // 이 프레임의 view는 다음 프레임부터 본다.
        REQUIRE(rig.Settles(1));
        REQUIRE(rig.Sends() && rig.Users(MeshAsset) == 2);

        // 잠깐 끊긴 view는 아무것도 바꾸지 않는다.
        rig.gi = render::DynamicGiMethod::None;
        REQUIRE(rig.Settles(KeepFrames - 1));
        rig.gi = method;
        REQUIRE(rig.Settles(2));

        rig.gi = render::DynamicGiMethod::None;
        REQUIRE(rig.Settles(KeepFrames));
        CHECK(rig.Clears() && rig.Users(MeshAsset) == 1);
    }
}

// 목표 크기나 최소 LOD가 바뀌면 다시 고른다.
TEST(WorldIntegration_IndirectMeshChoosesAgain) {
    IndirectRig rig;
    SettingsFixture settings(rig.allocator, rig.types);
    REQUIRE(settings.ready && rig.Show());
    const render::RenderMeshId coarse = rig.mesh;
    REQUIRE(settings.Assign("render.radia.surface_cache.mesh_target_screen_size", "0.4"));
    CHECK(rig.Sends() && rig.mesh != coarse && rig.resources.lastMeshKey.lod == 1);
    // LOD 0도 목표보다 작으면 가장 자세한 LOD다. 그리는 메시와 같아도 보낸다.
    REQUIRE(settings.Assign("render.radia.surface_cache.mesh_target_screen_size", "2"));
    CHECK(rig.Sends() && rig.Users(MeshAsset) == 1);

    REQUIRE(rig.MoveCamera(StaticDistances[1]) && rig.SwitchesTo(1));
    REQUIRE(rig.Static([](StaticMeshComponent& mesh) noexcept {
        mesh.SetOverrideMinLod(true);
        return mesh.SetMinLod(1).IsOk();
    }));
    CHECK(rig.Sends() && rig.Users(MeshAsset) == 1);
}

// 준비되기 전에는 보내지 않는다. 실패한 LOD는 보내지 않고 그리는 메시를 쓰게 둔다.
TEST(WorldIntegration_IndirectMeshWaitsUntilReady) {
    IndirectRig waiting;
    waiting.resources.waitingLod = IndirectLod;
    REQUIRE(waiting.Open() && waiting.Draw() && waiting.Settles(3));
    waiting.resources.waitingLod = NumericLimits<uint32>::Max();
    CHECK(waiting.Sends());

    IndirectRig failed;
    failed.resources.waitingLod = IndirectLod;
    failed.resources.waitingLodFailed = true;
    REQUIRE(failed.Open() && failed.Draw());
    CHECK(failed.Settles(3));
}

// 렌더 상태를 다시 만든 물체는 추가와 같은 packet에 싣는다. 머티리얼이 바뀌면 새 머티리얼이다.
TEST(WorldIntegration_IndirectMeshComesWithNewRow) {
    IndirectRig rig;
    REQUIRE(rig.Show());
    const render::RenderMeshId mesh = rig.mesh;
    const render::RenderMaterialId material = rig.material;
    rig.resources.Ensure(IndirectSecondMaterial).state = MaterialRenderState::Ready;
    for (const bool changesMaterial : {false, true}) {
        REQUIRE(rig.Static([&](StaticMeshComponent& component) noexcept {
            if (!changesMaterial) {
                return component.MarkSystemStateDirty(SystemStateKind::Render).IsOk();
            }

            SoftObjectRef<MaterialBase> next(rig.allocator);
            return next.TryAssign(IndirectSecondMaterial, {}).IsOk() &&
                   component.SetMaterial(0, next).IsOk();
        }));
        RenderSceneFrame frame;
        REQUIRE(rig.ViewFrame(frame));
        REQUIRE(Switches(frame));
        rig.instance = Changes(frame).adds[0].id;
        CHECK(rig.Takes(frame) && rig.mesh == mesh);
        CHECK((rig.material != material) == changesMaterial);
        rig.connection->Commit(true);
        CHECK(rig.Settles(2));
    }

    CHECK(rig.Users(MaterialAsset) == 0 && rig.Users(MeshAsset) == 2);
}

// 숨긴 섹션이 바뀌면 다시 보낸다.
TEST(WorldIntegration_IndirectMeshCarriesHiddenSections) {
    IndirectRig rig;
    REQUIRE(rig.OpenWithTwoSections(MaterialRenderState::Ready));
    REQUIRE(rig.Sends());
    EditorSectionView view;
    view.isolatedMaterial = 1;
    rig.scene->SetEditorSections(rig.component, view);
    RenderSceneFrame frame;
    REQUIRE(rig.ViewFrame(frame));
    REQUIRE(rig.Takes(frame));
    const render::RenderInstanceIndirectMesh& hidden = Changes(frame).indirectMeshes[0];
    REQUIRE(hidden.sectionMaterials.Size() == 2 && hidden.sectionStates.Size() == 2);
    CHECK((hidden.sectionStates[0] & render::RenderSectionHidden) != 0);
    CHECK((hidden.sectionStates[1] & render::RenderSectionHidden) == 0);
    rig.connection->Commit(true);
    CHECK(rig.Settles(2));

    // 메시를 바꿔도 보낸 것이 남는다.
    REQUIRE(rig.MoveCamera(StaticDistances[1]) && rig.SwitchesTo(1));
    CHECK(rig.Settles(2));

    rig.scene->SetEditorSections(rig.component, EditorSectionView{});
    REQUIRE(rig.ViewFrame(frame));
    REQUIRE(rig.Takes(frame));
    CHECK(Changes(frame).indirectMeshes[0].sectionStates.IsEmpty());
    rig.connection->Commit(true);
    CHECK(rig.Settles(2));
}

// 실패한 머티리얼의 섹션은 비워 보내고, 살아나면 다시 보낸다.
TEST(WorldIntegration_IndirectMeshRecoversFailedMaterial) {
    IndirectRig rig;
    REQUIRE(rig.OpenWithTwoSections(MaterialRenderState::Failed));
    RenderSceneFrame frame;
    REQUIRE(rig.ViewFrame(frame));
    REQUIRE(rig.Takes(frame) && Changes(frame).indirectMeshes[0].sectionMaterials.Size() == 2);
    CHECK(Changes(frame).indirectMeshes[0].sectionMaterials[1].IsNull());
    rig.connection->Commit(true);
    REQUIRE(rig.Settles(2));

    rig.resources.Ensure(IndirectSecondMaterial).state = MaterialRenderState::Ready;
    rig.resources.listedMaterials[0] = IndirectSecondMaterial;
    bool recovered = false;
    for (int32 round = 0; round < 3 && !recovered; ++round) {
        REQUIRE(rig.ViewFrame(frame));
        CHECK(KeepsInstances(frame));
        if (rig.Takes(frame)) {
            recovered = !Changes(frame).indirectMeshes[0].sectionMaterials[1].IsNull();
        }

        rig.connection->Commit(true);
    }

    CHECK(recovered && rig.Settles(2));
}

// 거부된 packet에 실었던 것은 다음 packet에 다시 싣는다.
TEST(WorldIntegration_IndirectMeshResendsAfterReject) {
    IndirectRig rig;
    REQUIRE(rig.Open() && rig.Draw());
    RenderSceneFrame frame;
    REQUIRE(rig.ViewFrame(frame));
    REQUIRE(rig.Takes(frame));
    rig.connection->Commit(false);
    CHECK(rig.Sends() && rig.Users(MeshAsset) == 2);

    REQUIRE(rig.Static(
        [](StaticMeshComponent& mesh) noexcept { return mesh.SetForcedLodModel(1).IsOk(); }));
    REQUIRE(rig.ViewFrame(frame));
    REQUIRE(Changes(frame).indirectMeshes.Size() == 1);
    CHECK(Changes(frame).indirectMeshes[0].mesh.IsNull());
    rig.connection->Commit(false);
    // 렌더러가 아직 갖고 있으므로 메시를 놓지 않는다.
    CHECK(rig.Users(MeshAsset) == 2);
    CHECK(rig.Clears() && rig.Users(MeshAsset) == 1);
}

// 보내는 프레임의 어느 할당이 실패해도 다음 프레임들이 한 번 보내고, 잡은 것을 남기지 않는다.
TEST(WorldIntegration_IndirectMeshRecoversFromAllocationFailure) {
    uint64 attempt = 1;
    for (bool failed = true; failed && attempt < MaxFailedAttempts; ++attempt) {
        IndirectRig rig;
        REQUIRE(rig.Open() && rig.Draw());
        RenderSceneFrame frame;
        failed = rig.FailingFrame(attempt, frame);
        usize sent = frame.packets.IsEmpty() ? 0 : Changes(frame).indirectMeshes.Size();
        for (int32 round = 0; round < RecoveryFrames; ++round) {
            REQUIRE(rig.ViewFrame(frame));
            CHECK(KeepsInstances(frame));
            sent += Changes(frame).indirectMeshes.Size();
            rig.connection->Commit(true);
        }

        CHECK(sent == 1 && rig.Users(MeshAsset) == 2);
        REQUIRE(rig.world->DestroyComponent(rig.component));
        REQUIRE(rig.Run(3));
        CHECK(rig.Users(MeshAsset) == 0 && rig.Users(MaterialAsset) == 0);
    }

    CHECK(attempt > 2 && attempt < MaxFailedAttempts);
}

} // namespace rocks::test
