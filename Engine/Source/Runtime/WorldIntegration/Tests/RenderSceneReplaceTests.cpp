#include "RenderSceneTestSupport.h"
#include "SkinnedMeshTestSupport.h"

#include <Base/InitializerList.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <TestSupport/Test.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>

// 컴포넌트가 렌더 상태를 다시 만들 때 옛 인스턴스를 새 것이 준비될 때까지 그리는 규칙의
// 시험이다(Docs/Design/RocksStrata 49.5절): 제거와 추가는 같은 packet, 기다리는 동안 이동·선택은 옛
// 인스턴스에, 실패한 머티리얼은 고쳐 저장하면 다시 그린다.
namespace rocks::test {

namespace render_scene_replace_tests_file {

using namespace rocks::test::render_scene_test_support;
using rocks::test::skinned_mesh_component_tests_file::HeroAsset;
using rocks::test::skinned_mesh_component_tests_file::SkinnedAssets;

constexpr AssetId ReplacementMaterial{Guid{0x5253525000000000ull, 1}};
constexpr AssetId ReplacementMesh{Guid{0x5253525000000000ull, 2}};

// 마지막 BuildFrame의 첫 packet 변경이다.
const render::SceneChangeList& Changes(const RenderSceneFrame& frame) noexcept {
    return frame.packets[0].changes;
}

// 인스턴스를 넣고 빼거나 메시를 바꾸는 변경이 없는지다.
bool KeepsInstances(const RenderSceneFrame& frame) noexcept {
    return Changes(frame).adds.IsEmpty() && Changes(frame).removes.IsEmpty() &&
           Changes(frame).meshUpdates.IsEmpty();
}

// MaterialAsset으로 그리는 메시 하나를 렌더러에 보낸 장면이다.
struct ReplaceRig : SceneRig {
    bool Show(MaterialRenderState state = MaterialRenderState::Ready) noexcept {
        if (!Begin()) {
            return false;
        }

        resources.Ensure(MaterialAsset).state = state;
        ObjectHandle actor;
        component = AddMesh(actor);
        RenderSceneFrame frame;
        if (component.IsNull() || !Frame(frame) || Changes(frame).adds.Size() != 1) {
            return false;
        }

        instance = Changes(frame).adds[0].id;
        connection->Commit(true);
        return true;
    }

    // 메시를 다시 읽은 것처럼 렌더 상태를 다시 만든다(slot 0 머티리얼은 material).
    bool Reload(AssetId material) noexcept {
        return IsTrue(
            world->With<StaticMeshComponent>(component, [&](StaticMeshComponent& mesh) noexcept {
                StaticMeshLoadInfo info(allocator);
                info.materialSlotCount = 1;
                info.renderLodCount = MeshLodCount;
                return info.renderSlotMaterials.TryPushBack(material).IsOk() &&
                       mesh.ApplyLoadedMeshInfo(MeshAsset, info).IsOk();
            }));
    }

    // 정적 메시를 lod로 고정한다.
    bool ForceLod(int32 lod) noexcept {
        return IsTrue(
            world->With<StaticMeshComponent>(component, [lod](StaticMeshComponent& mesh) noexcept {
                return mesh.SetForcedLodModel(lod + 1).IsOk();
            }));
    }

    // 컴포넌트 로더가 있는 두 번째 월드에 메시 하나를 그린다. 로더는 AssetManager에 묶이지 않아
    // 모든 요청이 실패한다(사본은 시험이 넣는다).
    bool ShowWithLoader() noexcept {
        const WorldSubsystemType withLoader[] = {
            RenderSceneSubsystem::Type(), LineBatchSubsystem::Type(), ComponentAssetLoader::Type()};
        WorldDesc desc;
        desc.name = "RenderSceneLoader";
        desc.context = {0x52534345ull, 3};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.kind = WorldKind::Game;
        desc.subsystems = withLoader;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created || !created.Value()->Initialize()) {
            return false;
        }

        secondWorld = Move(created.Value());
        secondScene = secondWorld->GetSubsystem<RenderSceneSubsystem>();
        ObjectHandle actor;
        if (secondScene == nullptr || !secondScene->AttachConnection(connection.Get()) ||
            !secondWorld->BeginPlay()) {
            return false;
        }

        resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
        component = AddMeshTo(*secondWorld, actor, MaterialAsset);
        RenderSceneFrame frame;
        if (component.IsNull() || !Frame(frame) || frame.packets.Size() != 2 ||
            frame.packets[1].changes.adds.Size() != 1) {
            return false;
        }

        instance = frame.packets[1].changes.adds[0].id;
        connection->Commit(true);
        return true;
    }

    bool Draws(render::RenderInstanceId id) const noexcept {
        const Optional<ObjectHandle> found = scene->FindComponent(id);
        return found.HasValue() && found.Value() == component;
    }

    ObjectHandle component{};
    render::RenderInstanceId instance;
};

} // namespace render_scene_replace_tests_file

using namespace render_scene_replace_tests_file;

// 모두 준비돼 있으면 다시 만든 다음 packet 하나에 옛 제거와 새 추가가 함께 간다. 거부되면 둘 다
// 다시 싣고, 받아들여진 뒤에는 싣지 않는다. 메시·머티리얼 사용자는 끊기지 않는다.
TEST(WorldIntegration_RenderSceneReplaceInOnePacket) {
    ReplaceRig rig;
    REQUIRE(rig.Show());
    REQUIRE(rig.Reload(MaterialAsset));
    render::RenderInstanceId next;
    for (bool accepted : {false, true}) {
        RenderSceneFrame frame;
        REQUIRE(rig.Frame(frame));
        REQUIRE(Changes(frame).removes.Size() == 1 && Changes(frame).adds.Size() == 1);
        CHECK(Changes(frame).removes[0] == rig.instance);
        next = Changes(frame).adds[0].id;
        CHECK(!(next == rig.instance));
        CHECK(Changes(frame).meshAdds.IsEmpty() && Changes(frame).materialAdds.IsEmpty());
        CHECK(rig.Draws(rig.instance));
        rig.connection->Commit(accepted);
    }

    CHECK(!rig.Draws(rig.instance) && rig.Draws(next));
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    CHECK(KeepsInstances(frame));
    CHECK(Changes(frame).meshRemoves.IsEmpty() && Changes(frame).materialRemoves.IsEmpty());
    CHECK(rig.scene->LivePrimitives() == 1 && rig.scene->PendingPrimitives() == 0);
    CHECK(rig.resources.Find(MeshAsset)->releases == 0);
    CHECK(rig.resources.Find(MaterialAsset)->releases == 0);
    rig.connection->Commit(true);
}

// 새 머티리얼을 기다리는 동안 옛 인스턴스를 그대로 그린다: 이동과 선택 표시가 그쪽으로 간다.
// 준비되면 한 packet에서 바뀌고, 옛 머티리얼은 그 뒤에 제거된다.
TEST(WorldIntegration_RenderSceneReplaceKeepsOldUntilReady) {
    constexpr double MovedX = 250.0;
    ReplaceRig rig;
    REQUIRE(rig.Show());
    REQUIRE(rig.Reload(ReplacementMaterial));
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    CHECK(KeepsInstances(frame) && Changes(frame).pendingLoads >= 1);
    CHECK(rig.Draws(rig.instance));
    CHECK(rig.scene->PendingPrimitives() == 1);
    rig.connection->Commit(true);

    REQUIRE(IsTrue(
        rig.world->With<StaticMeshComponent>(rig.component, [](StaticMeshComponent& mesh) noexcept {
            mesh.SetMobility(ComponentMobility::Movable);
            return mesh.SetRelativeLocation(Vec3d(MovedX, 0.0, 0.0)).IsOk();
        })));
    rig.scene->SetEditorSelection(rig.component, EditorSelectionMark::Selected);
    REQUIRE(rig.Frame(frame));
    CHECK(KeepsInstances(frame));
    REQUIRE(Changes(frame).transforms.Size() == 1 && Changes(frame).flagUpdates.Size() == 1);
    CHECK(Changes(frame).transforms[0].id == rig.instance);
    CHECK(Changes(frame).transforms[0].localToWorld.At(3, 0) == MovedX);
    CHECK(Changes(frame).flagUpdates[0].id == rig.instance);
    rig.connection->Commit(true);

    rig.resources.Ensure(ReplacementMaterial).state = MaterialRenderState::Ready;
    REQUIRE(rig.Frame(frame));
    REQUIRE(Changes(frame).removes.Size() == 1 && Changes(frame).adds.Size() == 1);
    CHECK(Changes(frame).removes[0] == rig.instance);
    REQUIRE(Changes(frame).materialAdds.Size() == 1);
    CHECK(Changes(frame).materialRemoves.IsEmpty());
    CHECK(Changes(frame).transforms.IsEmpty() && Changes(frame).flagUpdates.IsEmpty());
    const render::RenderInstanceDesc& added = Changes(frame).adds[0].desc;
    CHECK((added.flags & render::RenderInstanceEditorSelected) != 0);
    CHECK(added.localToWorld.At(3, 0) == MovedX);
    rig.connection->Commit(true);

    REQUIRE(rig.Frame(frame));
    CHECK(KeepsInstances(frame));
    CHECK(Changes(frame).materialRemoves.Size() == 1);
    rig.connection->Commit(true);
}

// 기다리는 동안 다시 만들어도 옛 인스턴스는 하나로 이어지고, 제거는 한 번이다.
TEST(WorldIntegration_RenderSceneReplaceAgainWhileWaiting) {
    ReplaceRig rig;
    REQUIRE(rig.Show());
    RenderSceneFrame frame;
    for (int32 round = 0; round < 3; ++round) {
        REQUIRE(rig.Reload(ReplacementMaterial));
        REQUIRE(rig.Frame(frame));
        CHECK(KeepsInstances(frame));
        CHECK(rig.Draws(rig.instance));
        CHECK(rig.scene->PendingPrimitives() == 1 && rig.scene->LivePrimitives() == 0);
        rig.connection->Commit(true);
    }

    rig.resources.Ensure(ReplacementMaterial).state = MaterialRenderState::Ready;
    REQUIRE(rig.Frame(frame));
    REQUIRE(Changes(frame).removes.Size() == 1 && Changes(frame).adds.Size() == 1);
    CHECK(Changes(frame).removes[0] == rig.instance);
    rig.connection->Commit(true);
    CHECK(rig.scene->LivePrimitives() == 1);
}

// 새 LOD를 기다리다 앞 LOD로 되돌아가면 그리던 인스턴스가 그대로 남고, 그 뒤에도 컴포넌트의
// 것이다.
TEST(WorldIntegration_RenderSceneLodRevertRestoresInstance) {
    ReplaceRig rig;
    REQUIRE(rig.Show());
    rig.resources.waitingLod = 1;
    RenderSceneFrame frame;
    for (int32 round = 0; round < 3; ++round) {
        for (const int32 lod : {1, 0}) {
            REQUIRE(rig.ForceLod(lod));
            REQUIRE(rig.Frame(frame));
            CHECK(KeepsInstances(frame));
            CHECK(rig.Draws(rig.instance));
            CHECK(rig.scene->PendingPrimitives() == static_cast<uint32>(lod));
            rig.connection->Commit(true);
        }
    }

    CHECK(rig.scene->LivePrimitives() == 1);
    REQUIRE(rig.Reload(MaterialAsset));
    REQUIRE(rig.Frame(frame));
    REQUIRE(Changes(frame).removes.Size() == 1 && Changes(frame).adds.Size() == 1);
    CHECK(Changes(frame).removes[0] == rig.instance);
    rig.connection->Commit(true);
}

// 새 LOD를 기다리는 동안 머티리얼이 바뀌었으면 앞 LOD로 되돌아가도 새로 보낸다.
TEST(WorldIntegration_RenderSceneLodRevertAfterReload) {
    ReplaceRig rig;
    REQUIRE(rig.Show());
    rig.resources.Ensure(ReplacementMaterial).state = MaterialRenderState::Ready;
    rig.resources.waitingLod = 1;
    REQUIRE(rig.ForceLod(1));
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    CHECK(KeepsInstances(frame));
    rig.connection->Commit(true);
    REQUIRE(rig.Reload(ReplacementMaterial));
    REQUIRE(rig.ForceLod(0));
    REQUIRE(rig.Frame(frame));
    REQUIRE(Changes(frame).removes.Size() == 1 && Changes(frame).adds.Size() == 1);
    CHECK(Changes(frame).removes[0] == rig.instance);
    rig.connection->Commit(true);
}

// 다시 만든 인스턴스가 거부된 채 LOD가 오가도 바꾸기 전 머티리얼의 옛 인스턴스를 되살리지 않는다.
TEST(WorldIntegration_RenderSceneLodRevertAfterRejectedAdd) {
    ReplaceRig rig;
    REQUIRE(rig.Show());
    rig.resources.Ensure(ReplacementMaterial).state = MaterialRenderState::Ready;
    REQUIRE(rig.Reload(ReplacementMaterial));
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(Changes(frame).adds.Size() == 1);
    rig.connection->Commit(false);
    rig.resources.waitingLod = 1;
    REQUIRE(rig.ForceLod(1));
    REQUIRE(rig.Frame(frame));
    CHECK(KeepsInstances(frame));
    CHECK(rig.Draws(rig.instance));
    rig.connection->Commit(true);
    REQUIRE(rig.ForceLod(0));
    REQUIRE(rig.Frame(frame));
    REQUIRE(Changes(frame).removes.Size() == 1 && Changes(frame).adds.Size() == 1);
    CHECK(Changes(frame).removes[0] == rig.instance);
    rig.connection->Commit(true);
}

// 실패한 머티리얼을 기본 머티리얼로 그리던 인스턴스는 되살리지 않는다(기다리는 동안 살아난
// 머티리얼을 놓치지 않는다).
TEST(WorldIntegration_RenderSceneLodRevertAfterFailedMaterial) {
    ReplaceRig rig;
    REQUIRE(rig.Show(MaterialRenderState::Failed));
    rig.resources.waitingLod = 1;
    REQUIRE(rig.ForceLod(1));
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    CHECK(KeepsInstances(frame));
    rig.connection->Commit(true);
    rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
    REQUIRE(rig.ForceLod(0));
    REQUIRE(rig.Frame(frame));
    // 행은 그대로 두고 살아난 머티리얼을 싣는다.
    REQUIRE(Changes(frame).removes.IsEmpty() && Changes(frame).adds.IsEmpty());
    REQUIRE(Changes(frame).meshUpdates.Size() == 1);
    CHECK(Changes(frame).meshUpdates[0].id == rig.instance);
    REQUIRE(Changes(frame).meshUpdates[0].sectionMaterials.Size() == 1);
    CHECK(!Changes(frame).meshUpdates[0].sectionMaterials[0].IsNull());
    rig.connection->Commit(true);
}

// 새 추가가 거부된 뒤 다시 만들면 옛 인스턴스를 이어받는다(거부된 새 인스턴스의 제거는 없다).
TEST(WorldIntegration_RenderSceneReplaceAfterRejectedAdd) {
    ReplaceRig rig;
    REQUIRE(rig.Show());
    REQUIRE(rig.Reload(MaterialAsset));
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(Changes(frame).adds.Size() == 1);
    rig.connection->Commit(false);
    REQUIRE(rig.Reload(MaterialAsset));
    REQUIRE(rig.Frame(frame));
    REQUIRE(Changes(frame).removes.Size() == 1 && Changes(frame).adds.Size() == 1);
    CHECK(Changes(frame).removes[0] == rig.instance);
    rig.connection->Commit(true);
}

// 기다리는 동안 컴포넌트를 지우면 옛 인스턴스가 바로 빠지고 추가는 없다.
TEST(WorldIntegration_RenderSceneReplaceComponentDestroyed) {
    ReplaceRig rig;
    REQUIRE(rig.Show());
    REQUIRE(rig.Reload(ReplacementMaterial));
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    CHECK(KeepsInstances(frame));
    rig.connection->Commit(true);
    REQUIRE(rig.world->DestroyComponent(rig.component));
    REQUIRE(rig.world->Settle());
    // 아직 그려지지만 가리킬 컴포넌트가 없다.
    CHECK(!rig.scene->FindComponent(rig.instance).HasValue());
    REQUIRE(rig.Frame(frame));
    REQUIRE(Changes(frame).removes.Size() == 1);
    CHECK(Changes(frame).removes[0] == rig.instance && Changes(frame).adds.IsEmpty());
    rig.connection->Commit(true);
    REQUIRE(rig.Frame(frame));
    CHECK(KeepsInstances(frame));
    CHECK(rig.scene->LivePrimitives() == 0 && rig.scene->PendingPrimitives() == 0);
    rig.connection->Commit(true);
}

// 장치 버퍼를 만들지 못한 메시도 다시 만들면 바로 바뀐다(옛 것도 같은 버퍼라 기다릴 것이 없다).
TEST(WorldIntegration_RenderSceneReplaceFailedBuffer) {
    ReplaceRig rig;
    REQUIRE(rig.Show());
    rig.resources.meshFailed = true;
    REQUIRE(rig.Reload(MaterialAsset));
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(Changes(frame).removes.Size() == 1 && Changes(frame).adds.Size() == 1);
    CHECK(Changes(frame).removes[0] == rig.instance && Changes(frame).pendingLoads == 0);
    rig.connection->Commit(true);
}

// 새 메시가 빈 메시면 옛 인스턴스를 바로 빼고 기다리지 않는다. 다시 채워지면 새 인스턴스를 보낸다.
TEST(WorldIntegration_RenderSceneReplaceEmptyMeshDropsOld) {
    ReplaceRig rig;
    REQUIRE(rig.Show());
    rig.resources.meshEmpty = true;
    REQUIRE(rig.Reload(MaterialAsset));
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(Changes(frame).removes.Size() == 1);
    CHECK(Changes(frame).removes[0] == rig.instance && Changes(frame).adds.IsEmpty());
    CHECK(Changes(frame).pendingLoads == 0 && rig.scene->PendingPrimitives() == 0);
    rig.connection->Commit(true);

    rig.resources.meshEmpty = false;
    REQUIRE(rig.Frame(frame));
    CHECK(Changes(frame).adds.Size() == 1 && Changes(frame).removes.IsEmpty());
    rig.connection->Commit(true);
}

// 새 인스턴스를 기다리는 동안 바꾼 섹션 보기는 화면에 있는 옛 인스턴스에 가고, 새 인스턴스는 지금
// 값으로 추가된다.
TEST(WorldIntegration_RenderSceneReplaceSendsSectionsToOld) {
    ReplaceRig rig;
    REQUIRE(rig.Show());
    rig.resources.Ensure(ReplacementMaterial).state = MaterialRenderState::Loading;
    REQUIRE(rig.Reload(ReplacementMaterial));
    EditorSectionView view;
    view.isolatedSection = 1;
    rig.scene->SetEditorSections(rig.component, view);
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(KeepsInstances(frame) && Changes(frame).sectionStateUpdates.Size() == 1);
    CHECK(Changes(frame).sectionStateUpdates[0].id == rig.instance);
    REQUIRE(Changes(frame).sectionStateUpdates[0].states.Size() == 1);
    CHECK(Changes(frame).sectionStateUpdates[0].states[0] == render::RenderSectionHidden);
    rig.connection->Commit(true);

    rig.resources.Ensure(ReplacementMaterial).state = MaterialRenderState::Ready;
    REQUIRE(rig.Frame(frame));
    REQUIRE(Changes(frame).adds.Size() == 1 && Changes(frame).removes.Size() == 1);
    CHECK(Changes(frame).sectionStateUpdates.IsEmpty());
    REQUIRE(Changes(frame).adds[0].desc.sectionStates.Size() == 1);
    CHECK(Changes(frame).adds[0].desc.sectionStates[0] == render::RenderSectionHidden);
    rig.connection->Commit(true);
}

// 메시 사본이 끝내 오지 않으면(로드 실패) 옛 인스턴스를 빼고, 적재 중으로 세지 않는다. 사본이 오면
// 다시 그린다.
TEST(WorldIntegration_RenderSceneReplaceLoadFailureDropsOld) {
    ReplaceRig rig;
    REQUIRE(rig.Begin());
    REQUIRE(rig.ShowWithLoader());
    REQUIRE(IsTrue(rig.secondWorld->With<StaticMeshComponent>(
        rig.component, [&](StaticMeshComponent& mesh) noexcept {
            // 다른 메시로 갔다가 돌아온다(되돌리기) — 렌더 상태는 다음 Tick에 한 번 다시 만든다.
            SoftObjectRef<StaticMesh> other(rig.allocator);
            other.asset = ReplacementMesh;
            SoftObjectRef<StaticMesh> same(rig.allocator);
            same.asset = MeshAsset;
            mesh.SetMobility(ComponentMobility::Movable);
            return mesh.SetStaticMesh(other).IsOk() && mesh.SetStaticMesh(same).IsOk() &&
                   !mesh.HasLoadedMeshInfo();
        })));
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets.Size() == 2);
    REQUIRE(frame.packets[1].changes.removes.Size() == 1);
    CHECK(frame.packets[1].changes.removes[0] == rig.instance);
    CHECK(frame.packets[1].changes.adds.IsEmpty() && frame.packets[1].changes.pendingLoads == 0);
    rig.connection->Commit(true);
    CHECK(rig.secondScene->PendingPrimitives() == 0);

    REQUIRE(IsTrue(rig.secondWorld->With<StaticMeshComponent>(
        rig.component, [&](StaticMeshComponent& mesh) noexcept {
            StaticMeshLoadInfo info(rig.allocator);
            info.materialSlotCount = 1;
            return info.renderSlotMaterials.TryPushBack(MaterialAsset).IsOk() &&
                   mesh.ApplyLoadedMeshInfo(MeshAsset, info).IsOk();
        })));
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[1].changes.adds.Size() == 1 && frame.packets[1].changes.removes.IsEmpty());
    rig.connection->Commit(true);
}

// 기다리는 동안 다시 만들어도 이미 잡은 메시와 머티리얼을 놓지 않는다(로드가 이어진다).
TEST(WorldIntegration_RenderSceneReplaceKeepsLoads) {
    ReplaceRig rig;
    REQUIRE(rig.Show());
    RenderSceneFrame frame;
    for (int32 round = 0; round < 3; ++round) {
        REQUIRE(rig.Reload(ReplacementMaterial));
        REQUIRE(rig.Frame(frame));
        rig.connection->Commit(true);
        CHECK(rig.resources.Find(ReplacementMaterial)->users == 1);
        CHECK(rig.resources.Find(ReplacementMaterial)->releases == 0);
    }
}

// 다른 메시를 정하면 옛 메시를 남기지 않는다(읽는 동안 비어 있다 — UE와 같다).
TEST(WorldIntegration_RenderSceneReplaceOtherMeshDropsOld) {
    ReplaceRig rig;
    REQUIRE(rig.Show());
    REQUIRE(IsTrue(rig.world->With<StaticMeshComponent>(
        rig.component, [&](StaticMeshComponent& mesh) noexcept {
            SoftObjectRef<StaticMesh> other(rig.allocator);
            other.asset = ReplacementMesh;
            mesh.SetMobility(ComponentMobility::Movable);
            return mesh.SetStaticMesh(other).IsOk();
        })));
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(Changes(frame).removes.Size() == 1);
    CHECK(Changes(frame).removes[0] == rig.instance && Changes(frame).adds.IsEmpty());
    rig.connection->Commit(true);
}

// 준비에 실패한 머티리얼은 기본 머티리얼로 그린다. 고쳐 저장해 새 판이 나오면 그 머티리얼로 다시
// 만든 인스턴스가 옛 것과 한 packet에서 바뀐다.
TEST(WorldIntegration_RenderSceneReplaceRecoversFailedMaterial) {
    ReplaceRig rig;
    REQUIRE(rig.Show(MaterialRenderState::Failed));
    CHECK(rig.resources.Find(MaterialAsset)->users == 1);
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    CHECK(KeepsInstances(frame));
    rig.connection->Commit(true);

    rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
    rig.resources.listedMaterials[0] = MaterialAsset;
    REQUIRE(rig.Frame(frame));
    const render::SceneChangeList& changes = Changes(frame);
    REQUIRE(changes.materialAdds.Size() == 1);
    REQUIRE(changes.removes.Size() == 1 && changes.adds.Size() == 1);
    CHECK(changes.removes[0] == rig.instance);
    REQUIRE(changes.adds[0].desc.sectionMaterials.Size() == 1);
    CHECK(changes.adds[0].desc.sectionMaterials[0] == changes.materialAdds[0].id);
    rig.connection->Commit(true);
    REQUIRE(rig.Frame(frame));
    CHECK(KeepsInstances(frame) && Changes(frame).materialRemoves.IsEmpty());
    rig.connection->Commit(true);
}

// skinned LOD가 바뀌면 새 LOD의 버퍼가 준비될 때까지 옛 LOD를 그린다.
TEST(WorldIntegration_RenderSceneReplaceSkinnedLodWaits) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    SkinnedAssets assets(rig);
    REQUIRE(assets.ready);
    auto lods = assets.ReadWithLods(rig.allocator, 3);
    REQUIRE(lods);
    auto spawned = rig.world->SpawnActor<SceneActor>();
    REQUIRE(spawned);
    auto added = rig.world->AddComponent<SkeletalMeshComponent>(spawned.Value());
    REQUIRE(added);
    const ObjectHandle mesh = added.Value();
    REQUIRE(IsTrue(rig.world->With<SkeletalMeshComponent>(
        mesh, [&](SkeletalMeshComponent& component) noexcept {
            SoftObjectRef<SkinnedAsset> hero(rig.allocator);
            return hero.TryAssign(HeroAsset, {}).IsOk() && component.SetSkinnedAsset(hero).IsOk() &&
                   component.ApplyLoadedSkinnedMesh(HeroAsset, lods).IsOk();
        })));
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(Changes(frame).adds.Size() == 1);
    const render::RenderInstanceId instance = Changes(frame).adds[0].id;
    rig.connection->Commit(true);

    rig.resources.meshReady = false;
    REQUIRE(IsTrue(
        rig.world->With<SkeletalMeshComponent>(mesh, [](SkeletalMeshComponent& component) noexcept {
            return component.SetForcedLodModel(3).IsOk();
        })));
    for (int32 round = 0; round < 2; ++round) {
        REQUIRE(rig.Frame(frame));
        CHECK(KeepsInstances(frame));
        CHECK(rig.resources.lastMeshKey.lod == 2);
        CHECK(rig.scene->FindComponent(instance).HasValue());
        rig.connection->Commit(true);
    }

    rig.resources.meshReady = true;
    REQUIRE(rig.Frame(frame));
    CHECK(Changes(frame).removes.IsEmpty() && Changes(frame).adds.IsEmpty());
    REQUIRE(Changes(frame).meshUpdates.Size() == 1);
    CHECK(Changes(frame).meshUpdates[0].id == instance);
    REQUIRE(Changes(frame).skinPoses.Size() == 1);
    CHECK(Changes(frame).skinPoses[0].id == instance);
    rig.connection->Commit(true);
}

} // namespace rocks::test
