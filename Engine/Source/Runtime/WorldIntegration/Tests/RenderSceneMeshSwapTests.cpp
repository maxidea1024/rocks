#include "MeshLodTestSupport.h"

#include <Base/InitializerList.h>
#include <TestSupport/Test.h>

// LOD만 바뀐 정적 메시를 장면의 행을 둔 채 바꾸는 시험이다(Docs/Design/EngineRuntime 30.9.7절
// ML5a). 인스턴스 묶음과 스플라인 메시, 구운 조명은 각자의 시험 파일에 있다.
namespace rocks::test {

namespace render_scene_mesh_swap_tests_file {

using namespace rocks::test::mesh_lod_test_support;

constexpr AssetId SwapSecondMaterial{Guid{0x5253535700000000ull, 1}};
constexpr AssetId SwapVolume{Guid{0x5253535700000000ull, 2}};

// 고정 LOD로 LOD를 바꾸는 정적 메시 하나가 있는 장면이다. LOD 1만 섹션이 둘이다(slot 0·1).
struct SwapRig : LodRig {
    bool Show(MaterialRenderState second = MaterialRenderState::Ready) noexcept {
        resources.twoSectionLod = 1;
        resources.Ensure(SwapSecondMaterial).state = second;
        if (!Begin() || !AddStatic() || !Static([](StaticMeshComponent& mesh) noexcept {
                mesh.SetMobility(ComponentMobility::Movable);
                return true;
            })) {
            return false;
        }

        StaticMeshLoadInfo info = MeshInfo();
        info.materialSlotCount = 2;
        RenderSceneFrame frame;
        if (!info.renderSlotMaterials.TryPushBack(SwapSecondMaterial) || !ApplyMesh(info) ||
            !Frame(frame) || Changes(frame).adds.Size() != 1) {
            return false;
        }

        instance = Changes(frame).adds[0].id;
        firstMesh = Changes(frame).adds[0].desc.mesh;
        connection->Commit(true);
        return Quiet();
    }

    bool ForceLod(int32 lod) noexcept {
        return Static([lod](StaticMeshComponent& mesh) noexcept {
            return mesh.SetForcedLodModel(lod + 1).IsOk();
        });
    }

    bool MoveTo(double x) noexcept {
        return Static([x](StaticMeshComponent& mesh) noexcept {
            return mesh.SetRelativeLocation(Vec3d(x, 0.0, 0.0)).IsOk();
        });
    }

    // 다음 프레임이 화면의 인스턴스에 아무 변경도 싣지 않는지다.
    bool Quiet() noexcept {
        RenderSceneFrame frame;
        const bool quiet = Frame(frame) && KeepsInstances(frame) && SendsNoValues(frame);
        connection->Commit(true);
        return quiet;
    }

    // 이동, 플래그, 섹션 상태의 변경이 없는지다.
    static bool SendsNoValues(const RenderSceneFrame& frame) noexcept {
        return Changes(frame).transforms.IsEmpty() && Changes(frame).flagUpdates.IsEmpty() &&
               Changes(frame).sectionStateUpdates.IsEmpty();
    }

    // 물체 하나를 x로 옮기는지다.
    static bool MovesTo(const RenderSceneFrame& frame, double x) noexcept {
        return Changes(frame).transforms.Size() == 1 &&
               Changes(frame).transforms[0].localToWorld.At(3, 0) == x;
    }

    // instance의 메시만 바꾸는지다.
    bool SwapsInstance(const RenderSceneFrame& frame) const noexcept {
        return Swaps(frame) && Changes(frame).meshUpdates[0].id == instance;
    }

    bool Draws(uint32 lod) const noexcept {
        const Optional<ObjectHandle> found = scene->FindComponent(instance);
        return found.HasValue() && found.Value() == component &&
               scene->FindInstanceLod(instance) == lod;
    }

    render::RenderInstanceId instance;
    render::RenderMeshId firstMesh;
};

} // namespace render_scene_mesh_swap_tests_file

using namespace render_scene_mesh_swap_tests_file;

// 교체는 새 메시의 섹션 머티리얼, 섹션 상태와 선택 플래그를 싣는다. 따로 다시 보내는 것은 없고, 옛
// 메시와 새 메시에 없는 머티리얼은 다음 프레임에 놓는다.
TEST(WorldIntegration_MeshSwapCarriesNewValues) {
    SwapRig rig;
    REQUIRE(rig.Show());
    rig.scene->SetEditorSelection(rig.component, EditorSelectionMark::Selected);
    EditorSectionView view;
    view.isolatedSection = 1;
    rig.scene->SetEditorSections(rig.component, view);
    REQUIRE(rig.Run(1));

    REQUIRE(rig.ForceLod(1));
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(rig.SwapsInstance(frame));
    const render::RenderInstanceMeshUpdate& update = Changes(frame).meshUpdates[0];
    REQUIRE(Changes(frame).meshAdds.Size() == 1 && Changes(frame).materialAdds.Size() == 1);
    CHECK(update.mesh == Changes(frame).meshAdds[0].id && update.mesh != rig.firstMesh);
    REQUIRE(update.sectionMaterials.Size() == 2 && update.sectionStates.Size() == 2);
    CHECK(update.sectionMaterials[1] == Changes(frame).materialAdds[0].id);
    CHECK(!update.sectionMaterials[0].IsNull());
    CHECK((update.sectionStates[0] & render::RenderSectionHidden) != 0);
    CHECK((update.sectionStates[1] & render::RenderSectionHidden) == 0);
    CHECK((update.flags & render::RenderInstanceEditorSelected) != 0);
    CHECK((update.flags & render::RenderInstanceVisible) != 0);
    CHECK(SwapRig::SendsNoValues(frame));
    // 받아들여지기 전에는 앞 LOD를 그린다.
    CHECK(rig.Draws(0));
    rig.connection->Commit(true);
    CHECK(rig.Draws(1));
    CHECK(rig.scene->LivePrimitives() == 1 && rig.scene->PendingPrimitives() == 0);

    REQUIRE(rig.Frame(frame));
    CHECK(KeepsInstances(frame) && SwapRig::SendsNoValues(frame));
    REQUIRE(Changes(frame).meshRemoves.Size() == 1);
    CHECK(Changes(frame).meshRemoves[0] == rig.firstMesh);
    rig.connection->Commit(true);
    REQUIRE(rig.Run(1));
    CHECK(rig.Users(MeshAsset) == 1 && rig.Users(SwapSecondMaterial) == 1);

    REQUIRE(rig.ForceLod(2));
    REQUIRE(rig.Frame(frame));
    REQUIRE(rig.SwapsInstance(frame));
    CHECK(Changes(frame).meshUpdates[0].sectionMaterials.Size() == 1);
    rig.connection->Commit(true);
    REQUIRE(rig.Frame(frame));
    CHECK(Changes(frame).meshRemoves.Size() == 1 && Changes(frame).materialRemoves.Size() == 1);
    rig.connection->Commit(true);
    REQUIRE(rig.Run(1));
    CHECK(rig.Users(MeshAsset) == 1 && rig.Users(SwapSecondMaterial) == 0);
    CHECK(rig.Draws(2) && rig.Quiet());
}

// 거부된 교체는 다음 packet에 다시 싣는다. 그사이의 이동은 앞 LOD를 그리는 행에 함께 간다.
TEST(WorldIntegration_MeshSwapResendsAfterReject) {
    constexpr double MovedX = 70.0;
    SwapRig rig;
    REQUIRE(rig.Show() && rig.ForceLod(1));
    for (int32 round = 0; round < 2; ++round) {
        RenderSceneFrame frame;
        REQUIRE(rig.Frame(frame));
        CHECK(rig.SwapsInstance(frame));
        rig.connection->Commit(false);
        CHECK(rig.Draws(0) && rig.scene->LivePrimitives() == 1);
    }

    REQUIRE(rig.MoveTo(MovedX));
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(rig.SwapsInstance(frame) && Changes(frame).transforms.Size() == 1);
    CHECK(Changes(frame).transforms[0].id == rig.instance);
    CHECK(Changes(frame).transforms[0].localToWorld.At(3, 0) == MovedX);
    rig.connection->Commit(true);
    CHECK(rig.Draws(1) && rig.Quiet());
}

// 새 LOD를 기다리는 동안의 이동, 선택, 섹션 보기는 화면의 행에 간다. 바꿀 때는 다시 보내지 않는다.
TEST(WorldIntegration_MeshSwapKeepsValuesSentWhileWaiting) {
    constexpr double MovedX = 30.0;
    SwapRig rig;
    REQUIRE(rig.Show());
    rig.resources.waitingLod = 1;
    REQUIRE(rig.ForceLod(1) && rig.Quiet());
    CHECK(rig.scene->PendingPrimitives() == 1);
    REQUIRE(rig.MoveTo(MovedX));
    rig.scene->SetEditorSelection(rig.component, EditorSelectionMark::Selected);
    EditorSectionView view;
    view.isolatedSection = 1;
    rig.scene->SetEditorSections(rig.component, view);
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    CHECK(KeepsInstances(frame));
    REQUIRE(Changes(frame).transforms.Size() == 1 && Changes(frame).flagUpdates.Size() == 1);
    REQUIRE(Changes(frame).sectionStateUpdates.Size() == 1);
    CHECK(Changes(frame).transforms[0].id == rig.instance);
    CHECK(Changes(frame).flagUpdates[0].id == rig.instance);
    CHECK(Changes(frame).sectionStateUpdates[0].id == rig.instance);
    rig.connection->Commit(true);

    rig.resources.waitingLod = NumericLimits<uint32>::Max();
    REQUIRE(rig.Frame(frame));
    REQUIRE(rig.SwapsInstance(frame));
    CHECK(SwapRig::SendsNoValues(frame));
    CHECK((Changes(frame).meshUpdates[0].flags & render::RenderInstanceEditorSelected) != 0);
    rig.connection->Commit(true);
    CHECK(rig.Draws(1) && rig.Quiet());
}

// packet을 만든 뒤 받아들여지기 전에 바뀐 이동과 velocity 지우기, 선택은 다음 packet이 같은 행에
// 싣는다.
TEST(WorldIntegration_MeshSwapKeepsChangesMadeBeforeCommit) {
    constexpr double MovedX = 45.0;
    SwapRig rig;
    REQUIRE(rig.Show() && rig.ForceLod(1));
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(rig.SwapsInstance(frame));
    REQUIRE(rig.MoveTo(MovedX));
    REQUIRE(rig.Static([](StaticMeshComponent& mesh) noexcept {
        mesh.ResetSceneVelocity();
        return true;
    }));
    rig.scene->SetEditorSelection(rig.component, EditorSelectionMark::Selected);
    rig.connection->Commit(true);

    REQUIRE(rig.Frame(frame));
    CHECK(KeepsInstances(frame));
    REQUIRE(Changes(frame).transforms.Size() == 1 && Changes(frame).flagUpdates.Size() == 1);
    CHECK(Changes(frame).transforms[0].id == rig.instance);
    CHECK(Changes(frame).transforms[0].localToWorld.At(3, 0) == MovedX);
    CHECK(Changes(frame).transforms[0].teleport);
    CHECK(Changes(frame).flagUpdates[0].id == rig.instance);
    rig.connection->Commit(true);
    CHECK(rig.Quiet());
}

// 거부된 뒤 앞 LOD로 돌아가면 아무것도 싣지 않고, 다른 LOD로 가면 그 메시를 싣는다.
TEST(WorldIntegration_MeshSwapChangesMindAfterReject) {
    SwapRig rig;
    REQUIRE(rig.Show() && rig.ForceLod(1));
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(rig.SwapsInstance(frame));
    rig.connection->Commit(false);
    REQUIRE(rig.ForceLod(0));
    CHECK(rig.Quiet() && rig.Draws(0));
    CHECK(rig.scene->PendingPrimitives() == 0);
    REQUIRE(rig.Run(2));
    CHECK(rig.Users(MeshAsset) == 1 && rig.Users(SwapSecondMaterial) == 0);

    REQUIRE(rig.ForceLod(1));
    REQUIRE(rig.Frame(frame));
    REQUIRE(rig.SwapsInstance(frame));
    const render::RenderMeshId rejected = Changes(frame).meshUpdates[0].mesh;
    rig.connection->Commit(false);
    REQUIRE(rig.ForceLod(2));
    REQUIRE(rig.Frame(frame));
    REQUIRE(rig.SwapsInstance(frame));
    CHECK(Changes(frame).meshUpdates[0].mesh != rejected);
    CHECK(Changes(frame).meshUpdates[0].sectionMaterials.Size() == 1);
    rig.connection->Commit(true);
    REQUIRE(rig.Run(2));
    CHECK(rig.Draws(2) && rig.Users(MeshAsset) == 1 && rig.Users(SwapSecondMaterial) == 0);
}

// 컴포넌트가 렌더 상태를 다시 만들면 추가할 때만 정하는 값이 바뀌었을 수 있다. LOD가 함께
// 바뀌었거나 싣던 교체가 있어도 빼고 넣는다.
TEST(WorldIntegration_MeshSwapGivesWayToRebuild) {
    for (const bool rejectedFirst : {false, true}) {
        SwapRig rig;
        REQUIRE(rig.Show() && rig.ForceLod(1));
        RenderSceneFrame frame;
        if (rejectedFirst) {
            REQUIRE(rig.Frame(frame));
            REQUIRE(rig.SwapsInstance(frame));
            rig.connection->Commit(false);
        }

        REQUIRE(rig.Static([](StaticMeshComponent& mesh) noexcept {
            return mesh.MarkSystemStateDirty(SystemStateKind::Render).IsOk();
        }));
        REQUIRE(rig.Frame(frame));
        REQUIRE(Switches(frame));
        CHECK(Changes(frame).removes[0] == rig.instance);
        const render::RenderInstanceId next = Changes(frame).adds[0].id;
        CHECK(!(next == rig.instance));
        rig.connection->Commit(true);
        CHECK(rig.scene->FindInstanceLod(next) == 1u && rig.scene->LivePrimitives() == 1);
        REQUIRE(rig.Run(2));
        CHECK(rig.Users(MeshAsset) == 1);
    }
}

// 교체를 기다리거나, 거부되었거나, 받아들여진 뒤에 컴포넌트를 없애면 제거는 한 번이다. 번호도 한
// 번만 돌아와서, 다음 두 메시가 서로 다른 번호를 받는다.
TEST(WorldIntegration_MeshSwapRemovesInstanceOnce) {
    enum class Moment : uint8 {
        Waiting,
        Rejected,
        Accepted
    };
    for (const Moment moment : {Moment::Waiting, Moment::Rejected, Moment::Accepted}) {
        SwapRig rig;
        REQUIRE(rig.Show());
        rig.resources.waitingLod = moment == Moment::Waiting ? 1u : NumericLimits<uint32>::Max();
        REQUIRE(rig.ForceLod(1));
        RenderSceneFrame frame;
        REQUIRE(rig.Frame(frame));
        CHECK(rig.SwapsInstance(frame) == (moment != Moment::Waiting));
        rig.connection->Commit(moment != Moment::Rejected);
        REQUIRE(rig.world->DestroyComponent(rig.component));
        REQUIRE(rig.world->Settle());
        CHECK(!rig.scene->FindComponent(rig.instance).HasValue());
        REQUIRE(rig.Frame(frame));
        REQUIRE(Changes(frame).removes.Size() == 1);
        CHECK(Changes(frame).removes[0] == rig.instance);
        CHECK(Changes(frame).adds.IsEmpty() && Changes(frame).meshUpdates.IsEmpty());
        rig.connection->Commit(true);
        REQUIRE(rig.Quiet());
        CHECK(rig.scene->LivePrimitives() == 0 && rig.scene->PendingPrimitives() == 0);
        CHECK(rig.Users(MeshAsset) == 0 && rig.Users(MaterialAsset) == 0);
        CHECK(rig.Users(SwapSecondMaterial) == 0);

        ObjectHandle first;
        ObjectHandle second;
        REQUIRE(!rig.AddMesh(first).IsNull() && !rig.AddMesh(second).IsNull());
        REQUIRE(rig.Frame(frame));
        REQUIRE(Changes(frame).adds.Size() == 2);
        CHECK(Changes(frame).adds[0].id.slot.index != Changes(frame).adds[1].id.slot.index);
        rig.connection->Commit(true);
    }
}

// 준비된 머티리얼의 추가가 미뤄졌으면(볼륨 텍스처를 기다린다) 교체도 기다린다. 맞지 않는 교체를
// 받은 렌더러는 행을 뺀다. 그동안의 이동은 화면의 행에 간다.
TEST(WorldIntegration_MeshSwapWaitsForPostponedMaterial) {
    SwapRig rig;
    REQUIRE(rig.Show());
    FakeResources::Entry& second = rig.resources.Ensure(SwapSecondMaterial);
    second.volumes[0] = SwapVolume;
    second.volumeCount = 1;
    REQUIRE(rig.ForceLod(1));
    CHECK(rig.Quiet() && rig.Quiet());
    CHECK(rig.Draws(0));
    REQUIRE(rig.MoveTo(15.0));
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    CHECK(KeepsInstances(frame) && Changes(frame).materialAdds.IsEmpty());
    REQUIRE(Changes(frame).transforms.Size() == 1);
    CHECK(Changes(frame).transforms[0].id == rig.instance);
    rig.connection->Commit(true);

    rig.resources.Ensure(SwapVolume).svtState = SparseVolumeTextureRenderState::Ready;
    REQUIRE(rig.Frame(frame));
    REQUIRE(rig.SwapsInstance(frame) && Changes(frame).materialAdds.Size() == 1);
    REQUIRE(Changes(frame).meshUpdates[0].sectionMaterials.Size() == 2);
    CHECK(Changes(frame).meshUpdates[0].sectionMaterials[1] == Changes(frame).materialAdds[0].id);
    CHECK(Changes(frame).transforms.IsEmpty());
    rig.connection->Commit(true);
    CHECK(rig.Draws(1) && rig.Quiet());
}

// 실패한 머티리얼의 섹션을 비운 교체가 거부된 사이에 머티리얼이 살아나면 그 머티리얼로 바꾼다.
TEST(WorldIntegration_MeshSwapRecoversFailedMaterial) {
    SwapRig rig;
    REQUIRE(rig.Show(MaterialRenderState::Failed) && rig.ForceLod(1));
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(rig.SwapsInstance(frame));
    REQUIRE(Changes(frame).meshUpdates[0].sectionMaterials.Size() == 2);
    CHECK(Changes(frame).meshUpdates[0].sectionMaterials[1].IsNull());
    rig.connection->Commit(false);

    rig.resources.Ensure(SwapSecondMaterial).state = MaterialRenderState::Ready;
    rig.resources.listedMaterials[0] = SwapSecondMaterial;
    REQUIRE(rig.Frame(frame));
    REQUIRE(rig.SwapsInstance(frame));
    REQUIRE(Changes(frame).meshUpdates[0].sectionMaterials.Size() == 2);
    CHECK(!Changes(frame).meshUpdates[0].sectionMaterials[1].IsNull());
    rig.connection->Commit(true);
    CHECK(rig.Draws(1) && rig.Quiet() && rig.Quiet());
    CHECK(rig.Users(MeshAsset) == 1 && rig.Users(SwapSecondMaterial) == 1);
}

// 한 점 그림자 CVar는 교체를 기다리는 동안 화면의 행에 가고, 교체를 싣는 packet에서 바뀌면 교체가
// 싣는다. 거부되면 다음 교체가 다시 싣는다.
TEST(WorldIntegration_MeshSwapCarriesSingleSampleShadow) {
    constexpr uint32 SingleSample = render::RenderInstanceSingleSampleStationaryShadow;
    const StringView name = "render.shadow.force_single_sample_stationary";
    SwapRig rig;
    SettingsFixture settings(rig.allocator, rig.types);
    REQUIRE(settings.ready && rig.Show());
    rig.resources.waitingLod = 1;
    REQUIRE(rig.ForceLod(1) && rig.Quiet());
    REQUIRE(settings.Assign(name, "true"));
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(KeepsInstances(frame) && Changes(frame).flagUpdates.Size() == 1);
    CHECK(Changes(frame).flagUpdates[0].id == rig.instance);
    CHECK((Changes(frame).flagUpdates[0].flags & SingleSample) != 0);
    rig.connection->Commit(true);

    rig.resources.waitingLod = NumericLimits<uint32>::Max();
    REQUIRE(settings.Assign(name, "false"));
    for (const bool accepted : {false, true}) {
        REQUIRE(rig.Frame(frame));
        REQUIRE(rig.SwapsInstance(frame));
        CHECK(SwapRig::SendsNoValues(frame));
        CHECK((Changes(frame).meshUpdates[0].flags & SingleSample) == 0);
        rig.connection->Commit(accepted);
    }

    CHECK(rig.Draws(1) && rig.Quiet());
}

// picking 결과의 섹션 번호는 그 프레임이 그린 LOD의 것이다. 결과가 오는 사이 메시가 바뀌면 id가
// 같아도 버린다. 교체를 실은 packet의 결과는 새 LOD의 것이고, 거부된 packet은 메시를 바꾸지 않는다.
TEST(WorldIntegration_MeshSwapPickKnowsItsLod) {
    SwapRig rig;
    REQUIRE(rig.Show());
    RenderSceneSubsystem& scene = *rig.scene;
    REQUIRE(scene.NoteEditorPickFrame(1));
    CHECK(scene.FindPickedInstanceLod(1, rig.instance) == 0u);
    CHECK(!scene.FindPickedInstanceLod(0, rig.instance).HasValue());
    CHECK(!scene.FindPickedInstanceLod(2, rig.instance).HasValue());
    CHECK(!scene.FindPickedInstanceLod(1, render::RenderInstanceId{}).HasValue());

    REQUIRE(rig.ForceLod(1));
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(rig.SwapsInstance(frame));
    REQUIRE(scene.NoteEditorPickFrame(2));
    rig.connection->Commit(false);
    CHECK(scene.FindPickedInstanceLod(1, rig.instance) == 0u);

    REQUIRE(rig.Frame(frame));
    REQUIRE(rig.SwapsInstance(frame));
    REQUIRE(scene.NoteEditorPickFrame(3));
    rig.connection->Commit(true);
    CHECK(!scene.FindPickedInstanceLod(1, rig.instance).HasValue());
    CHECK(scene.FindPickedInstanceLod(3, rig.instance) == 1u);
    // 그 뒤의 프레임은 메시를 바꾸지 않았다.
    REQUIRE(rig.Quiet() && scene.NoteEditorPickFrame(4) && rig.Quiet());
    CHECK(scene.FindPickedInstanceLod(3, rig.instance) == 1u);
    CHECK(scene.FindPickedInstanceLod(4, rig.instance) == 1u);
}

// 바꾸는 프레임의 어느 할당이 실패해도 다음 프레임들이 바꾸고, 잡은 것을 남기지 않는다.
TEST(WorldIntegration_MeshSwapRecoversFromAllocationFailure) {
    constexpr double MovedX = 25.0;
    uint64 attempt = 1;
    for (bool failed = true; failed && attempt < MaxFailedAttempts; ++attempt) {
        SwapRig rig;
        REQUIRE(rig.Show() && rig.ForceLod(1));
        // 실패한 packet의 이동도 잃지 않는다.
        REQUIRE(rig.MoveTo(MovedX));
        RenderSceneFrame frame;
        failed = rig.FailingFrame(attempt, frame);
        bool hasMoved = !frame.packets.IsEmpty() && SwapRig::MovesTo(frame, MovedX);
        for (int32 round = 0; round < RecoveryFrames; ++round) {
            REQUIRE(rig.ViewFrame(frame));
            hasMoved = hasMoved || SwapRig::MovesTo(frame, MovedX);
            rig.connection->Commit(true);
        }

        CHECK(hasMoved);
        CHECK(rig.scene->LivePrimitives() == 1 && rig.scene->PendingPrimitives() == 0);
        CHECK(rig.Users(MeshAsset) == 1 && rig.Users(SwapSecondMaterial) == 1);
        CHECK(rig.resources.lastMeshKey.lod == 1);
    }

    CHECK(attempt > 2 && attempt < MaxFailedAttempts);
}

} // namespace rocks::test
