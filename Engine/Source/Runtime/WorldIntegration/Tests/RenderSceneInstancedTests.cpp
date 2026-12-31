#include "InstancedSceneCopy.h"
#include "RenderSceneTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <TestSupport/Test.h>
#include <WorldIntegration/Components/InstancedStaticMeshInstances.h>

// 인스턴스 정적 메시가 장면 packet으로 나가는 규칙의 시험이다(Docs/Design/EngineRuntime 43.12절
// 시험 6, ERD263).
namespace rocks::test {

namespace render_scene_instanced_tests_file {

using namespace rocks::test::render_scene_test_support;
using namespace rocks::test::instanced_scene_copy;

constexpr AssetId InstancedReplacementMaterial{Guid{0x5253494e00000000ull, 1}};

// 인스턴스 메시 하나를 그리는 장면이다. 받아들인 packet을 렌더러처럼 적용한다: 장면 인스턴스는 늘
// 하나 이하이고 갱신은 그 인스턴스의 것이어야 한다.
struct InstancedRig : SceneRig {
    InstancedRig() noexcept : shown(allocator) {
    }

    // 인스턴스 count개를 가진 컴포넌트를 더한다.
    bool Open(int32 count) noexcept {
        if (!Begin()) {
            return false;
        }

        resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
        component = AddMeshTo<InstancedStaticMeshComponent>(*world, actor, MaterialAsset);
        return !component.IsNull() && Edit([count](InstancedStaticMeshComponent& ism) noexcept {
            ism.SetMobility(ComponentMobility::Movable);
            for (int32 index = 0; index < count; ++index) {
                if (!ism.AddInstance(RenderAt(index * 100.0))) {
                    return false;
                }
            }

            return true;
        });
    }

    bool Show(int32 count) noexcept {
        return Open(count) && Step() && !instance.slot.IsNull() && Matches();
    }

    template <class Function>
    bool Edit(Function&& function) noexcept {
        return IsTrue(world->With<InstancedStaticMeshComponent>(component, function));
    }

    bool Reload(AssetId material) noexcept {
        return Edit([&](InstancedStaticMeshComponent& mesh) noexcept {
            StaticMeshLoadInfo info(allocator);
            info.materialSlotCount = 1;
            info.renderLodCount = MeshLodCount;
            if (!info.lodScreenSizes.TryAppend(lodScreenSizes)) {
                return false;
            }

            return info.renderSlotMaterials.TryPushBack(material).IsOk() &&
                   mesh.ApplyLoadedMeshInfo(MeshAsset, info).IsOk();
        });
    }

    bool ForceLod(int32 lod) noexcept {
        return Edit([lod](InstancedStaticMeshComponent& mesh) noexcept {
            return mesh.SetForcedLodModel(lod + 1).IsOk();
        });
    }

    // packet 하나를 만들어 받아들이거나(적용한다) 거부한다.
    bool Step(bool accepted = true) noexcept {
        if (!Frame(frame)) {
            return false;
        }

        const bool applied = !accepted || Receive();
        connection->Commit(accepted);
        return applied;
    }

    // 카메라 하나를 camera에 두고 packet 하나를 만들어 받아들인다. LOD는 앞 프레임의 view로 고른다.
    bool StepFrom(const Vec3d& camera) noexcept {
        (void)arena.Reset();
        if (!world->Tick(1.0 / 60.0)) {
            return false;
        }

        connection->Update();
        Vec3d location = camera;
        const auto fill = [](void* user, World&, Span<render::ViewDesc> out) noexcept -> uint32 {
            render::ViewDesc& view = out[0];
            view.id = render::ViewId{SlotHandle{0, 1}};
            view.cameraLocation = *static_cast<const Vec3d*>(user);
            view.horizontalFov = math::Pi<double> * 0.5;
            view.renderSize = IntVec2(1000, 1000);
            view.bufferSize = IntVec2(1000, 1000);
            view.outputSize = IntVec2(1000, 1000);
            return 1;
        };
        if (!connection->BuildFrame(arena, fill, &location, frame)) {
            return false;
        }

        const bool applied = Receive();
        connection->Commit(true);
        return applied;
    }

    bool Receive() noexcept {
        for (const render::RenderInstanceId removed : Changes().removes) {
            if (!(removed == instance)) {
                return false;
            }

            instance = render::RenderInstanceId{};
        }

        for (const render::RenderInstanceAdd& added : Changes().adds) {
            if (!instance.slot.IsNull() ||
                added.desc.kind != render::RenderInstanceKind::InstancedStaticMesh) {
                return false;
            }

            instance = added.id;
            shown.slots.Clear();
        }

        // 메시를 바꿔도 행의 자리는 그대로다.
        for (const render::RenderInstanceMeshUpdate& update : Changes().meshUpdates) {
            if (instance.slot.IsNull() || !(update.id == instance)) {
                return false;
            }
        }

        for (const render::RenderInstanceGroupUpdate& update : Changes().instanceGroupUpdates) {
            if (instance.slot.IsNull() || !(update.id == instance) || !shown.Apply(update)) {
                return false;
            }
        }

        return true;
    }

    // 장면의 자리가 컴포넌트의 지금 인스턴스와 같은지다.
    bool Matches() noexcept {
        return Edit([this](InstancedStaticMeshComponent& ism) noexcept {
            return SameAsComponent(shown, ism);
        });
    }

    const render::SceneChangeList& Changes() const noexcept {
        return frame.packets[0].changes;
    }

    // 장면 인스턴스를 넣거나 빼거나 메시를 바꾸지 않았다.
    bool KeepsInstance() const noexcept {
        return Changes().adds.IsEmpty() && Changes().removes.IsEmpty() &&
               Changes().meshUpdates.IsEmpty();
    }

    // 장면 인스턴스를 둔 채 메시만 바꿨다.
    bool SwapsMesh() const noexcept {
        return Changes().adds.IsEmpty() && Changes().removes.IsEmpty() &&
               Changes().meshUpdates.Size() == 1;
    }

    ObjectHandle actor{};
    ObjectHandle component{};
    RenderSceneFrame frame;
    render::RenderInstanceId instance;
    SceneCopy shown;
    // Reload가 넣는 LOD마다의 화면 크기다. 비면 자동으로 고르지 않는다.
    Span<const float> lodScreenSizes;
};

} // namespace render_scene_instanced_tests_file

using namespace render_scene_instanced_tests_file;

// 추가와 같은 packet에 모든 자리를 싣고, 그 뒤에는 바뀐 자리만 싣는다. 컴포넌트가 움직이면 변환
// 하나만, 바뀐 것이 없으면 아무것도 싣지 않는다.
TEST(WorldIntegration_RenderSceneInstancedSendsChanges) {
    InstancedRig rig;
    REQUIRE(rig.Show(3));
    REQUIRE(rig.Changes().instanceGroupUpdates.Size() == 1);
    CHECK(rig.Changes().instanceGroupUpdates[0].all);

    REQUIRE(rig.Step());
    CHECK(rig.KeepsInstance() && rig.Changes().instanceGroupUpdates.IsEmpty());

    REQUIRE(rig.Edit([](InstancedStaticMeshComponent& ism) noexcept {
        return ism.UpdateInstanceTransform(1, RenderAt(-70.0)).IsOk() &&
               ism.AddInstance(RenderAt(900.0)).IsOk();
    }));
    REQUIRE(rig.Step());
    CHECK(rig.KeepsInstance() && rig.Changes().transforms.IsEmpty());
    REQUIRE(rig.Changes().instanceGroupUpdates.Size() == 1);
    CHECK(!rig.Changes().instanceGroupUpdates[0].all);
    CHECK(rig.Changes().instanceGroupUpdates[0].transformSlots.Size() == 2);
    CHECK(rig.Matches());

    REQUIRE(rig.Edit([](InstancedStaticMeshComponent& ism) noexcept {
        return ism.SetRelativeLocation(Vec3d(0.0, 40.0, 0.0)).IsOk();
    }));
    REQUIRE(rig.Step());
    CHECK(rig.KeepsInstance() && rig.Changes().instanceGroupUpdates.IsEmpty());
    REQUIRE(rig.Changes().transforms.Size() == 1);
    CHECK(rig.Changes().transforms[0].id == rig.instance);
}

// 정적 메시와 한 장면에 있어도 종류와 갱신이 섞이지 않는다.
TEST(WorldIntegration_RenderSceneInstancedBesideStaticMesh) {
    InstancedRig rig;
    REQUIRE(rig.Open(2));
    ObjectHandle other;
    REQUIRE(!rig.AddMesh(other).IsNull());
    REQUIRE(rig.Frame(rig.frame));
    const render::SceneChangeList& changes = rig.Changes();
    REQUIRE(changes.adds.Size() == 2 && changes.instanceGroupUpdates.Size() == 1);
    uint32 groups = 0;
    for (const render::RenderInstanceAdd& added : changes.adds) {
        const bool isGroup = added.desc.kind == render::RenderInstanceKind::InstancedStaticMesh;
        CHECK(isGroup || added.desc.kind == render::RenderInstanceKind::StaticMesh);
        CHECK(isGroup == (added.id == changes.instanceGroupUpdates[0].id));
        groups += isGroup ? 1u : 0u;
    }

    CHECK(groups == 1);
    rig.connection->Commit(true);
}

// 묶음은 멀어도 화면 크기로 LOD를 고르지 않는다(43.12절). 컴포넌트의 최소 LOD와 고정 LOD는 따른다.
TEST(WorldIntegration_RenderSceneInstancedKeepsComponentLod) {
    constexpr float ScreenSizes[MeshLodCount] = {1.0f, 0.5f, 0.25f};
    const Vec3d camera(-100000.0, 0.0, 0.0);
    InstancedRig rig;
    REQUIRE(rig.Show(3));
    rig.lodScreenSizes = ScreenSizes;
    REQUIRE(rig.Reload(MaterialAsset) && rig.StepFrom(camera) && rig.StepFrom(camera));
    REQUIRE(rig.StepFrom(camera));
    CHECK(rig.KeepsInstance() && rig.scene->FindInstanceLod(rig.instance) == 0u);

    REQUIRE(rig.Edit([](InstancedStaticMeshComponent& mesh) noexcept {
        mesh.SetOverrideMinLod(true);
        return mesh.SetMinLod(1).IsOk();
    }));
    REQUIRE(rig.StepFrom(camera) && rig.StepFrom(camera));
    CHECK(rig.scene->FindInstanceLod(rig.instance) == 1u && rig.Matches());
    REQUIRE(rig.ForceLod(2) && rig.StepFrom(camera) && rig.StepFrom(camera));
    CHECK(rig.scene->FindInstanceLod(rig.instance) == 2u && rig.Matches());
}

// 고를 수 없는 컴포넌트는 그 표시를 달고 나가고, 바꾸면 다시 실린다.
TEST(WorldIntegration_RenderSceneInstancedUnselectable) {
    InstancedRig rig;
    REQUIRE(rig.Show(2));
    CHECK((rig.Changes().adds[0].desc.flags & render::RenderInstanceEditorUnpickable) == 0);
    REQUIRE(rig.Edit([](InstancedStaticMeshComponent& ism) noexcept {
        ism.SetSelectable(false);
        return !ism.IsSelectable();
    }));
    REQUIRE(rig.Step());
    REQUIRE(rig.Changes().adds.Size() == 1);
    CHECK((rig.Changes().adds[0].desc.flags & render::RenderInstanceEditorUnpickable) != 0);
    CHECK(rig.Matches());
}

// 장면이 담는 인스턴스 수는 장치의 typed 버퍼 원소 수와 버퍼 크기에서 나온다.
TEST(WorldIntegration_RenderSceneInstanceLimit) {
    // 인스턴스 하나의 float4 수다(Shared/GpuSceneLayout.h GpuSceneInstanceFloat4Count).
    constexpr uint32 InstanceRows = 13;
    InstancedRig rig;
    REQUIRE(rig.Begin());
    graphics::DeviceLimits& limits = rig.device.MutableCaps().limits;
    limits.texelBufferElements = 65536;
    limits.bufferBytes = 1u << 30;
    CHECK(rig.scene->MaxSceneInstances() == 65536 / InstanceRows);
    limits.bufferBytes = uint64{16} * InstanceRows * 100;
    CHECK(rig.scene->MaxSceneInstances() == 100);
    REQUIRE(rig.scene->AttachConnection(nullptr));
    CHECK(rig.scene->MaxSceneInstances() == NumericLimits<uint32>::Max());
}

// 거부된 추가는 다음 추가와 함께 모든 자리를, 거부된 갱신은 그 뒤의 변경과 합쳐 다시 싣는다.
TEST(WorldIntegration_RenderSceneInstancedResendsRejected) {
    InstancedRig rig;
    REQUIRE(rig.Open(4));
    REQUIRE(rig.Step(false));
    CHECK(rig.Changes().adds.Size() == 1 && rig.Changes().instanceGroupUpdates.Size() == 1);
    REQUIRE(rig.Edit(
        [](InstancedStaticMeshComponent& ism) noexcept { return ism.RemoveInstance(1).IsOk(); }));
    REQUIRE(rig.Step());
    REQUIRE(rig.Changes().adds.Size() == 1 && rig.Changes().instanceGroupUpdates.Size() == 1);
    CHECK(rig.Changes().instanceGroupUpdates[0].all);
    CHECK(rig.Matches());

    for (const bool accepted : {false, true}) {
        REQUIRE(rig.Edit([accepted](InstancedStaticMeshComponent& ism) noexcept {
            return ism.UpdateInstanceTransform(accepted ? 2 : 0, RenderAt(33.0)).IsOk();
        }));
        REQUIRE(rig.Step(accepted));
        CHECK(rig.KeepsInstance());
        REQUIRE(rig.Changes().instanceGroupUpdates.Size() == 1);
        CHECK(rig.Changes().instanceGroupUpdates[0].transformSlots.Size() == (accepted ? 2 : 1));
    }

    CHECK(rig.Matches());
}

// 마지막 인스턴스를 지우면 장면에서 빠지고, 다시 더하면 새로 들어간다. 한 프레임 안에서 비웠다
// 채워도 지금 인스턴스만 그린다.
TEST(WorldIntegration_RenderSceneInstancedEmptyGroupLeaves) {
    InstancedRig rig;
    REQUIRE(rig.Show(2));
    REQUIRE(rig.Edit(
        [](InstancedStaticMeshComponent& ism) noexcept { return ism.ClearInstances().IsOk(); }));
    REQUIRE(rig.Step());
    CHECK(rig.Changes().removes.Size() == 1 && rig.Changes().adds.IsEmpty());
    CHECK(rig.Changes().instanceGroupUpdates.IsEmpty() && rig.instance.slot.IsNull());
    CHECK(rig.scene->LivePrimitives() == 0 && rig.scene->PendingPrimitives() == 0);

    REQUIRE(rig.Edit([](InstancedStaticMeshComponent& ism) noexcept {
        return ism.AddInstance(RenderAt(5.0)).IsOk();
    }));
    REQUIRE(rig.Step());
    CHECK(rig.Changes().adds.Size() == 1 && rig.Matches());

    REQUIRE(rig.Edit([](InstancedStaticMeshComponent& ism) noexcept {
        return ism.ClearInstances().IsOk() && ism.AddInstance(RenderAt(7.0)).IsOk() &&
               ism.AddInstance(RenderAt(8.0)).IsOk();
    }));
    REQUIRE(rig.Step());
    CHECK(!rig.instance.slot.IsNull() && rig.Matches());
}

// 숨은 동안 바뀐 것은 다시 보일 때 모든 자리로 나간다.
TEST(WorldIntegration_RenderSceneInstancedHiddenChanges) {
    InstancedRig rig;
    REQUIRE(rig.Show(3));
    REQUIRE(rig.Edit([](InstancedStaticMeshComponent& ism) noexcept {
        ism.SetVisibility(false);
        return ism.RemoveInstance(0).IsOk();
    }));
    REQUIRE(rig.Step());
    CHECK(rig.instance.slot.IsNull() && rig.Changes().instanceGroupUpdates.IsEmpty());
    REQUIRE(rig.Edit([](InstancedStaticMeshComponent& ism) noexcept {
        return ism.AddInstance(RenderAt(-3.0)).IsOk();
    }));
    REQUIRE(rig.Step());
    CHECK(rig.Changes().instanceGroupUpdates.IsEmpty());
    REQUIRE(rig.Edit([](InstancedStaticMeshComponent& ism) noexcept {
        ism.SetVisibility(true);
        return true;
    }));
    REQUIRE(rig.Step());
    REQUIRE(rig.Changes().instanceGroupUpdates.Size() == 1);
    CHECK(rig.Changes().instanceGroupUpdates[0].all && rig.Matches());
}

// 새 머티리얼을 기다리는 동안 아직 그려지는 앞 인스턴스가 지금 값을 받는다. 준비되면 새 인스턴스가
// 모든 자리를 받고 앞 것이 빠진다.
TEST(WorldIntegration_RenderSceneInstancedUpdatesWhileWaiting) {
    InstancedRig rig;
    REQUIRE(rig.Show(3));
    const render::RenderInstanceId first = rig.instance;
    REQUIRE(rig.Reload(InstancedReplacementMaterial));
    REQUIRE(rig.Edit(
        [](InstancedStaticMeshComponent& ism) noexcept { return ism.RemoveInstance(1).IsOk(); }));
    REQUIRE(rig.Step());
    CHECK(rig.KeepsInstance() && rig.scene->PendingPrimitives() == 1);
    CHECK(rig.instance == first && rig.Matches());

    REQUIRE(rig.Edit([](InstancedStaticMeshComponent& ism) noexcept {
        return ism.UpdateInstanceTransform(1, RenderAt(61.0)).IsOk();
    }));
    REQUIRE(rig.Step());
    REQUIRE(rig.KeepsInstance() && rig.Changes().instanceGroupUpdates.Size() == 1);
    CHECK(rig.Changes().instanceGroupUpdates[0].transformSlots.Size() == 1);
    CHECK(rig.Matches());

    rig.resources.Ensure(InstancedReplacementMaterial).state = MaterialRenderState::Ready;
    REQUIRE(rig.Step());
    REQUIRE(rig.Changes().adds.Size() == 1 && rig.Changes().removes.Size() == 1);
    REQUIRE(rig.Changes().instanceGroupUpdates.Size() == 1);
    CHECK(rig.Changes().instanceGroupUpdates[0].all);
    CHECK(!(rig.instance == first) && rig.Matches());
}

// 새 머티리얼을 기다리는 동안 비웠다 채우면 앞 인스턴스가 빠지고, 준비된 뒤 지금 인스턴스만
// 들어간다.
TEST(WorldIntegration_RenderSceneInstancedRefillsWhileWaiting) {
    InstancedRig rig;
    REQUIRE(rig.Show(3));
    REQUIRE(rig.Reload(InstancedReplacementMaterial));
    REQUIRE(rig.Step());
    REQUIRE(rig.Edit([](InstancedStaticMeshComponent& ism) noexcept {
        return ism.ClearInstances().IsOk() && ism.AddInstance(RenderAt(12.0)).IsOk();
    }));
    REQUIRE(rig.Step());
    CHECK(rig.instance.slot.IsNull() || rig.Matches());

    rig.resources.Ensure(InstancedReplacementMaterial).state = MaterialRenderState::Ready;
    REQUIRE(rig.Step());
    CHECK(!rig.instance.slot.IsNull() && rig.Matches());
}

// 연결을 뗀 동안 바뀐 것은 다시 붙인 뒤의 추가가 모든 자리로 싣는다.
TEST(WorldIntegration_RenderSceneInstancedLateConnection) {
    InstancedRig rig;
    REQUIRE(rig.Show(3));
    REQUIRE(rig.scene->AttachConnection(nullptr));
    REQUIRE(rig.Edit([](InstancedStaticMeshComponent& ism) noexcept {
        return ism.RemoveInstance(0).IsOk() && ism.AddInstance(RenderAt(44.0)).IsOk() &&
               ism.AddInstance(RenderAt(45.0)).IsOk();
    }));
    // 뗀 동안에는 이 World의 packet이 없고(쓰지 않게 된 메시를 없애는 장면 없는 packet만 있다)
    // 렌더러는 장면을 버린다.
    REQUIRE(rig.Frame(rig.frame));
    for (const render::RendererFramePacket& packet : rig.frame.packets) {
        CHECK(packet.scene == render::RenderSceneId{} && packet.changes.adds.IsEmpty());
    }

    rig.connection->Commit(true);
    rig.instance = render::RenderInstanceId{};
    REQUIRE(rig.scene->AttachConnection(rig.connection.Get()));
    REQUIRE(rig.Step());
    REQUIRE(rig.Changes().adds.Size() == 1 && rig.Changes().instanceGroupUpdates.Size() == 1);
    CHECK(rig.Changes().instanceGroupUpdates[0].all && rig.Matches());
}

// 새 LOD를 기다리다 앞 LOD로 되돌아가도 갱신이 끊기거나 빠지지 않는다.
TEST(WorldIntegration_RenderSceneInstancedLodRevert) {
    InstancedRig rig;
    REQUIRE(rig.Show(3));
    const render::RenderInstanceId first = rig.instance;
    rig.resources.waitingLod = 1;
    for (const int32 lod : {1, 0, 1, 0}) {
        REQUIRE(rig.ForceLod(lod));
        REQUIRE(rig.Edit([lod](InstancedStaticMeshComponent& ism) noexcept {
            return ism.UpdateInstanceTransform(lod, RenderAt(200.0 + lod)).IsOk() &&
                   ism.AddInstance(RenderAt(300.0)).IsOk();
        }));
        REQUIRE(rig.Step());
        CHECK(rig.KeepsInstance() && rig.instance == first);
        CHECK(rig.Matches());
    }
}

// LOD를 바꿔도 자리를 처음부터 다시 보내지 않는다. 기다리는 동안과 바꾸는 packet에서 바뀐 자리만
// 보낸다. 거부된 packet의 변경은 다시 싣는다.
TEST(WorldIntegration_RenderSceneInstancedSwapSendsChangedSlots) {
    InstancedRig rig;
    REQUIRE(rig.Show(3));
    const render::RenderInstanceId first = rig.instance;
    rig.resources.waitingLod = 1;
    REQUIRE(rig.ForceLod(1));
    REQUIRE(rig.Edit([](InstancedStaticMeshComponent& ism) noexcept {
        return ism.UpdateInstanceTransform(2, RenderAt(640.0)).IsOk();
    }));
    REQUIRE(rig.Step());
    REQUIRE(rig.KeepsInstance() && rig.Changes().instanceGroupUpdates.Size() == 1);
    CHECK(!rig.Changes().instanceGroupUpdates[0].all && rig.Matches());

    rig.resources.waitingLod = NumericLimits<uint32>::Max();
    REQUIRE(rig.Edit([](InstancedStaticMeshComponent& ism) noexcept {
        return ism.UpdateInstanceTransform(0, RenderAt(-30.0)).IsOk();
    }));
    for (const bool accepted : {false, true}) {
        REQUIRE(rig.Step(accepted));
        REQUIRE(rig.SwapsMesh() && rig.Changes().instanceGroupUpdates.Size() == 1);
        CHECK(rig.Changes().meshUpdates[0].id == first);
        CHECK(!rig.Changes().instanceGroupUpdates[0].all);
        CHECK(rig.Changes().instanceGroupUpdates[0].transformSlots.Size() == 1);
    }

    CHECK(rig.scene->FindInstanceLod(first) == 1u && rig.Matches());
    REQUIRE(rig.Step());
    CHECK(rig.KeepsInstance() && rig.Changes().instanceGroupUpdates.IsEmpty());

    // 바꾼 뒤의 변경도 같은 행에 간다.
    REQUIRE(rig.Edit([](InstancedStaticMeshComponent& ism) noexcept {
        return ism.AddInstance(RenderAt(70.0)).IsOk() && ism.RemoveInstance(0).IsOk();
    }));
    REQUIRE(rig.Step());
    REQUIRE(rig.KeepsInstance() && rig.Changes().instanceGroupUpdates.Size() == 1);
    CHECK(!rig.Changes().instanceGroupUpdates[0].all);
    CHECK(rig.instance == first && rig.Matches());
}

// 새 추가가 거부된 뒤 다시 기다리게 되면 갱신은 앞 인스턴스로 돌아간다.
TEST(WorldIntegration_RenderSceneInstancedRejectedReplace) {
    InstancedRig rig;
    REQUIRE(rig.Show(3));
    const render::RenderInstanceId first = rig.instance;
    rig.resources.Ensure(InstancedReplacementMaterial).state = MaterialRenderState::Ready;
    REQUIRE(rig.Reload(InstancedReplacementMaterial));
    REQUIRE(rig.Step(false));
    CHECK(rig.Changes().adds.Size() == 1 && rig.Changes().removes.Size() == 1);

    rig.resources.waitingLod = 1;
    REQUIRE(rig.ForceLod(1));
    REQUIRE(rig.Edit(
        [](InstancedStaticMeshComponent& ism) noexcept { return ism.RemoveInstance(0).IsOk(); }));
    REQUIRE(rig.Step());
    CHECK(rig.KeepsInstance() && rig.instance == first);
    CHECK(rig.Matches());
}

// 워커가 미리 만든 배열은 보내기 전에 메시를 다시 읽어도 그대로 쓴다.
TEST(WorldIntegration_RenderSceneInstancedKeepsPreparedPayload) {
    constexpr int32 Seed = 5;
    InstancedRig rig;
    REQUIRE(rig.Open(0));
    const render::RenderInstancePayload* made = nullptr;
    REQUIRE(rig.Edit([&](InstancedStaticMeshComponent& ism) noexcept {
        ism.SetInstancingRandomSeed(Seed);
        InstancedStaticMeshInstances next(rig.allocator);
        const bool prepared =
            next.Assign(MakeInstances(rig.allocator, 20), Array<float>(rig.allocator), 0).IsOk() &&
            next.Prepare(Seed).IsOk();
        made = next.Payload().Get();
        return prepared && ism.SetInstances(Move(next)).IsOk();
    }));
    REQUIRE(rig.Reload(MaterialAsset));
    REQUIRE(rig.Step());
    REQUIRE(rig.Changes().instanceGroupUpdates.Size() == 1);
    CHECK(rig.Changes().instanceGroupUpdates[0].all.Get() == made && rig.Matches());
}

// 그리던 컴포넌트를 없애면 장면 인스턴스만 빠진다.
TEST(WorldIntegration_RenderSceneInstancedDestroyed) {
    InstancedRig rig;
    REQUIRE(rig.Show(2));
    REQUIRE(rig.world->DestroyActor(rig.actor));
    REQUIRE(rig.Step());
    CHECK(rig.Changes().removes.Size() == 1 && rig.Changes().instanceGroupUpdates.IsEmpty());
    CHECK(rig.instance.slot.IsNull() && rig.scene->LivePrimitives() == 0);
}

} // namespace rocks::test
