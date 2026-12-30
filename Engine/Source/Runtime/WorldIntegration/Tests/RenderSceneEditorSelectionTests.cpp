#include "RenderSceneTestSupport.h"

#include <Core/Memory/SystemAllocator.h>
#include <RenderBase/RenderLane.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Lights/PointLightComponent.generated.h>
#include <World/Lights/PointLightComponent.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>
#include <WorldIntegration/Rendering/EditorSelectionOutlineIds.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

// 편집 선택 송신 시험이다(Docs/Design/Renderer 49.4·49.5절 SP-RN2): 선택 표시가 인스턴스 추가
// 플래그와 플래그 갱신으로 가고(받아들여지지 않으면 다시), 표시는 인스턴스를 다시 만들어도
// 이어지며, 렌더 인스턴스 id → 컴포넌트 찾기는 받아들여진 살아 있는 인스턴스만이다.
using namespace rocks;

namespace render_scene_editor_selection_tests_file {

using namespace rocks::test::render_scene_test_support;

namespace {

constexpr uint32 SelectionBits =
    render::RenderInstanceEditorSelected | render::RenderInstanceEditorSubdued;

} // namespace

// 묶음의 자리를 함께 주면 그 인스턴스가 살아 있을 때만 컴포넌트를 찾는다(Renderer 55.5절 RSI3a).
// 지운 자리를 새 인스턴스가 받아도 세대가 달라 옛 결과와 맞지 않는다.
TEST(WorldIntegration_RenderSceneFindsPickedInstances) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    rig.resources.meshReady = true;
    rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
    ObjectHandle actor;
    const ObjectHandle component =
        rig.AddMeshTo<InstancedStaticMeshComponent>(*rig.world, actor, MaterialAsset);
    REQUIRE(!component.IsNull());
    PrimitiveInstanceId ids[2];
    REQUIRE(rig.world->With<InstancedStaticMeshComponent>(
        component, [&ids](InstancedStaticMeshComponent& ism) noexcept {
            for (int32 index = 0; index < 2; ++index) {
                REQUIRE(ism.AddInstance(Transform::Identity()));
                auto id = ism.GetInstanceId(index);
                REQUIRE(id);
                ids[index] = id.Value();
            }
        }));
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets.Size() == 1 && frame.packets[0].changes.adds.Size() == 1);
    const render::RenderInstanceId instance = frame.packets[0].changes.adds[0].id;
    rig.connection->Commit(true);

    const render::EditorPickInstanceSlot last{ids[1].slot, ids[1].generation};
    CHECK(rig.scene->FindComponent(instance, last).HasValue());
    CHECK(rig.scene->FindComponent(instance, render::EditorPickInstanceSlot{}).HasValue());
    CHECK(!rig.scene->FindComponent(render::RenderInstanceId{SlotHandle{999, 1}}, last).HasValue());

    REQUIRE(rig.world->With<InstancedStaticMeshComponent>(
        component,
        [](InstancedStaticMeshComponent& ism) noexcept { REQUIRE(ism.RemoveInstance(1)); }));
    CHECK(!rig.scene->FindComponent(instance, last).HasValue());
    CHECK(rig.scene
              ->FindComponent(instance,
                              render::EditorPickInstanceSlot{ids[0].slot, ids[0].generation})
              .HasValue());
    REQUIRE(rig.world->With<InstancedStaticMeshComponent>(
        component, [&last](InstancedStaticMeshComponent& ism) noexcept {
            REQUIRE(ism.AddInstance(Transform::Identity()));
            auto id = ism.GetInstanceId(1);
            REQUIRE(id);
            CHECK(id.Value().slot == last.slot && id.Value().generation != last.generation);
        }));
    CHECK(!rig.scene->FindComponent(instance, last).HasValue());

    // 묶음이 아닌 컴포넌트에는 자리가 없다.
    const ObjectHandle mesh = rig.AddMesh(actor);
    REQUIRE(!mesh.IsNull());
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.adds.Size() == 1);
    const render::RenderInstanceId single = frame.packets[0].changes.adds[0].id;
    rig.connection->Commit(true);
    CHECK(rig.scene->FindComponent(single).HasValue());
    CHECK(!rig.scene->FindComponent(single, last).HasValue());
}

TEST(WorldIntegration_RenderSceneEditorSelectionFlags) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    rig.resources.meshReady = true;
    ObjectHandle actor;
    const ObjectHandle component = rig.AddMesh(actor);
    REQUIRE(!component.IsNull());
    rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;

    // 추가 전 표시는 추가 플래그에 실린다. 받아들여지기 전에는 id로 찾지 못한다.
    rig.scene->SetEditorSelection(component, EditorSelectionMark::Selected);
    CHECK(rig.scene->GetEditorSelection(component) == EditorSelectionMark::Selected);
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets.Size() == 1 && frame.packets[0].changes.adds.Size() == 1);
    const render::RenderInstanceId instance = frame.packets[0].changes.adds[0].id;
    CHECK((frame.packets[0].changes.adds[0].desc.flags & SelectionBits) ==
          render::RenderInstanceEditorSelected);
    CHECK(!rig.scene->FindComponent(instance).HasValue());
    rig.connection->Commit(true);
    REQUIRE(rig.scene->FindComponent(instance).HasValue());
    CHECK(rig.scene->FindComponent(instance).Value() == component);
    // 모르는 index·다른 generation은 비어 있다.
    CHECK(!rig.scene->FindComponent(render::RenderInstanceId{SlotHandle{999, 1}}).HasValue());
    CHECK(!rig.scene
               ->FindComponent(render::RenderInstanceId{
                   SlotHandle{instance.slot.index, instance.slot.generation + 1}})
               .HasValue());

    // 바뀌지 않으면 플래그 갱신이 없다.
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.flagUpdates.IsEmpty());
    rig.connection->Commit(true);

    // 하위 선택: 전체 플래그(보임 등 포함)를 갱신으로 보낸다. 받아들여지지 않으면 다시 실린다.
    rig.scene->SetEditorSelection(component, EditorSelectionMark::Subdued);
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.flagUpdates.Size() == 1);
    const render::RenderInstanceFlagsUpdate update = frame.packets[0].changes.flagUpdates[0];
    CHECK(update.id == instance);
    CHECK((update.flags & SelectionBits) == SelectionBits);
    CHECK((update.flags & render::RenderInstanceVisible) != 0);
    rig.connection->Commit(false);
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.flagUpdates.Size() == 1);
    CHECK((frame.packets[0].changes.flagUpdates[0].flags & SelectionBits) == SelectionBits);
    rig.connection->Commit(true);
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.flagUpdates.IsEmpty());
    rig.connection->Commit(true);

    // 선택을 켰다가 같은 프레임 안에 원래대로 돌리면 갱신이 없다.
    rig.scene->SetEditorSelection(component, EditorSelectionMark::Selected);
    rig.scene->SetEditorSelection(component, EditorSelectionMark::Subdued);
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.flagUpdates.IsEmpty());
    rig.connection->Commit(true);

    // 풀기: 두 비트가 모두 꺼진 갱신이다.
    rig.scene->SetEditorSelection(component, EditorSelectionMark::None);
    CHECK(rig.scene->GetEditorSelection(component) == EditorSelectionMark::None);
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.flagUpdates.Size() == 1);
    CHECK((frame.packets[0].changes.flagUpdates[0].flags & SelectionBits) == 0);
    rig.connection->Commit(true);
}

TEST(WorldIntegration_RenderSceneEditorSelectionSurvivesRecreation) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    rig.resources.meshReady = true;
    ObjectHandle actor;
    const ObjectHandle component = rig.AddMesh(actor);
    REQUIRE(!component.IsNull());
    rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.adds.Size() == 1);
    const render::RenderInstanceId first = frame.packets[0].changes.adds[0].id;
    CHECK((frame.packets[0].changes.adds[0].desc.flags & SelectionBits) == 0);
    rig.connection->Commit(true);

    // 숨기면 인스턴스가 빠진다(그 id로는 찾지 못한다). 표시는 표에 남아 다시 보일 때 추가 플래그에
    // 실린다.
    rig.scene->SetEditorSelection(component, EditorSelectionMark::Selected);
    REQUIRE(
        rig.world
            ->With<StaticMeshComponent>(
                component, [](StaticMeshComponent& value) noexcept { value.SetVisibility(false); })
            .IsOk());
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.removes.Size() == 1);
    CHECK(frame.packets[0].changes.flagUpdates.IsEmpty());
    rig.connection->Commit(true);
    CHECK(!rig.scene->FindComponent(first).HasValue());
    REQUIRE(
        rig.world
            ->With<StaticMeshComponent>(
                component, [](StaticMeshComponent& value) noexcept { value.SetVisibility(true); })
            .IsOk());
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.adds.Size() == 1);
    CHECK((frame.packets[0].changes.adds[0].desc.flags & SelectionBits) ==
          render::RenderInstanceEditorSelected);
    const render::RenderInstanceId second = frame.packets[0].changes.adds[0].id;
    rig.connection->Commit(true);
    REQUIRE(rig.scene->FindComponent(second).HasValue());
    CHECK(rig.scene->FindComponent(second).Value() == component);

    // 컴포넌트를 지우면 표 항목도 사라진다(Prepare). 지운 id는 찾지 못한다.
    REQUIRE(rig.world->DestroyComponent(component));
    REQUIRE(rig.Frame(frame));
    rig.connection->Commit(true);
    REQUIRE(rig.Frame(frame));
    rig.connection->Commit(true);
    CHECK(rig.scene->GetEditorSelection(component) == EditorSelectionMark::None);
    CHECK(!rig.scene->FindComponent(second).HasValue());
    // 빈 handle은 무동작이다.
    rig.scene->SetEditorSelection(ObjectHandle{}, EditorSelectionMark::Selected);
    CHECK(rig.scene->GetEditorSelection(ObjectHandle{}) == EditorSelectionMark::None);
    REQUIRE(rig.Settle());
}

// 외곽선 묶음 번호(Renderer 45.2.13절): 28개까지 겹치지 않고, 많이 골랐다가 줄이거나 한꺼번에
// 바꿔도 겹친 채 남지 않으며, 그대로인 묶음은 번호를 지킨다.
TEST(WorldIntegration_EditorSelectionOutlineIds) {
    SystemAllocator allocator;
    constexpr uint32 Count = render::RenderInstanceEditorOutlineCount;
    const auto group = [](uint32 index) noexcept { return ObjectHandle{1, index, 1}; };
    // [first, last) 묶음이 쓰는 번호 가운데 가장 많이 겹친 수다(범위 밖 번호면 0).
    const auto mostShared = [&](const EditorSelectionOutlineIds& ids, uint32 first,
                                uint32 last) noexcept -> uint32 {
        uint32 uses[Count] = {};
        uint32 most = 0;
        for (uint32 index = first; index < last; ++index) {
            const uint32 outline = ids.OutlineOf(group(index));
            if (outline >= Count) {
                return 0;
            }

            most = ++uses[outline] > most ? uses[outline] : most;
        }

        return most;
    };

    EditorSelectionOutlineIds ids(allocator);
    for (uint32 index = 0; index < Count; ++index) {
        REQUIRE(ids.AddUser(group(index)));
    }

    // 아직 정하지 않은 번호는 0이고, 정하면 모두 다르다.
    CHECK(ids.OutlineOf(group(Count - 1)) == 0 && ids.OutlineOf(group(Count)) == 0);
    ids.Assign();
    CHECK(mostShared(ids, 0, Count) == 1);

    // 사용자가 둘이면 하나를 빼도 묶음이 남는다. 모르는 묶음을 빼도 아무 일이 없다.
    REQUIRE(ids.AddUser(group(5)));
    ids.RemoveUser(group(5));
    ids.RemoveUser(ObjectHandle{});
    CHECK(ids.GroupCount() == Count);

    // 하나를 바꾸면 나머지는 번호를 지키고 새 묶음이 빈 번호를 받는다.
    uint32 before[Count] = {};
    for (uint32 index = 0; index < Count; ++index) {
        before[index] = ids.OutlineOf(group(index));
    }

    REQUIRE(ids.AddUser(group(Count)));
    ids.RemoveUser(group(5));
    CHECK(ids.GroupCount() == Count);
    ids.Assign();
    CHECK(ids.OutlineOf(group(Count)) == before[5]);
    for (uint32 index = 0; index < Count; ++index) {
        CHECK(index == 5 || ids.OutlineOf(group(index)) == before[index]);
    }

    // 넘치면 고르게 나눠 쓰고, 줄이면 겹치던 묶음이 빈 번호로 흩어진다.
    REQUIRE(ids.AddUser(group(5)));
    ids.RemoveUser(group(Count));
    for (uint32 index = Count; index < Count + 12; ++index) {
        REQUIRE(ids.AddUser(group(index)));
    }

    ids.Assign();
    CHECK(mostShared(ids, 0, Count + 12) == 2);
    for (uint32 index = 0; index < Count + 12; ++index) {
        // 번호를 함께 쓰는 쌍을 둘 다 남긴다(0–11과 28–39).
        if (index >= 12 && index < Count) {
            ids.RemoveUser(group(index));
        }
    }

    ids.Assign();
    CHECK(ids.GroupCount() == 24);
    CHECK(mostShared(ids, 0, 12) == 1 && mostShared(ids, Count, Count + 12) == 1);
    for (uint32 left = 0; left < 12; ++left) {
        for (uint32 right = Count; right < Count + 12; ++right) {
            CHECK(ids.OutlineOf(group(left)) != ids.OutlineOf(group(right)));
        }
    }

    // 넣는 것이 먼저이고 빼는 것이 나중인 교체다. 도중에는 30개를 넘어도 끝나면 겹치지 않는다.
    EditorSelectionOutlineIds swapped(allocator);
    for (uint32 index = 0; index < 15; ++index) {
        REQUIRE(swapped.AddUser(group(index)));
    }

    swapped.Assign();
    for (uint32 index = 15; index < 30; ++index) {
        REQUIRE(swapped.AddUser(group(index)));
    }

    for (uint32 index = 0; index < 15; ++index) {
        swapped.RemoveUser(group(index));
    }

    swapped.Assign();
    CHECK(swapped.GroupCount() == 15 && mostShared(swapped, 15, 30) == 1);

    test::NFailAllocator failing(allocator);
    EditorSelectionOutlineIds broken(failing);
    failing.FailOnAttempt(1);
    CHECK(broken.AddUser(group(0)).Error() == ErrorCode::OutOfMemory);
    CHECK(broken.GroupCount() == 0);
    failing.DisableFailure();
    REQUIRE(broken.AddUser(group(0)));
    broken.Assign();
    CHECK(broken.GroupCount() == 1 && mostShared(broken, 0, 1) == 1);
}

// 선택이 28개를 넘었다가 줄면, 남은 인스턴스의 겹친 번호를 갱신으로 바로잡는다. 다시 고르는 순서에
// 기대지 않는다.
TEST(WorldIntegration_RenderSceneEditorSelectionSpreadsOutlines) {
    constexpr uint32 Meshes = render::RenderInstanceEditorOutlineCount + 8;
    SceneRig rig;
    REQUIRE(rig.Begin());
    rig.resources.meshReady = true;
    rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
    ObjectHandle components[Meshes];
    for (ObjectHandle& component : components) {
        ObjectHandle actor;
        component = rig.AddMesh(actor);
        REQUIRE(!component.IsNull());
        rig.scene->SetEditorSelection(component, EditorSelectionMark::Selected);
    }

    // 인스턴스마다 렌더러가 지금 가진 번호다.
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    const Span<const render::RenderInstanceAdd> adds = frame.packets[0].changes.adds;
    REQUIRE(adds.Size() == Meshes);
    render::RenderInstanceId instances[Meshes];
    uint32 outlines[Meshes] = {};
    for (uint32 index = 0; index < Meshes; ++index) {
        instances[index] = adds[index].id;
        outlines[index] = adds[index].desc.flags & render::RenderInstanceEditorOutlineMask;
    }

    rig.connection->Commit(true);

    // 번호를 함께 쓰는 한 쌍만 남긴다.
    uint32 first = Meshes;
    uint32 second = Meshes;
    for (uint32 left = 0; left < Meshes && first == Meshes; ++left) {
        for (uint32 right = left + 1; right < Meshes; ++right) {
            if (outlines[left] == outlines[right]) {
                first = left;
                second = right;
                break;
            }
        }
    }

    REQUIRE((first < Meshes && second < Meshes));
    for (uint32 index = 0; index < Meshes; ++index) {
        const Optional<ObjectHandle> component = rig.scene->FindComponent(instances[index]);
        REQUIRE(component.HasValue());
        if (index != first && index != second) {
            rig.scene->SetEditorSelection(component.Value(), EditorSelectionMark::None);
        }
    }

    REQUIRE(rig.Frame(frame));
    for (const render::RenderInstanceFlagsUpdate& update : frame.packets[0].changes.flagUpdates) {
        for (uint32 index = 0; index < Meshes; ++index) {
            if (instances[index] == update.id) {
                outlines[index] = update.flags & render::RenderInstanceEditorOutlineMask;
            }
        }
    }

    CHECK(outlines[first] != outlines[second]);
    rig.connection->Commit(true);
    REQUIRE(rig.Settle());
}

// 메시의 묶음이다: 다른 Actor는 다른 번호이고, 직접 고른 컴포넌트는 자기 묶음으로 옮긴다. 한
// Actor의 여러 컴포넌트가 한 번호인 것은 지형 시험이 본다(RenderSceneTerrainEditorSelection).
TEST(WorldIntegration_RenderSceneEditorSelectionGroupsByActor) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    rig.resources.meshReady = true;
    rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
    ObjectHandle actors[2];
    const ObjectHandle mesh = rig.AddMesh(actors[0]);
    const ObjectHandle other = rig.AddMesh(actors[1]);
    REQUIRE((!mesh.IsNull() && !other.IsNull()));
    rig.scene->SetEditorSelection(mesh, EditorSelectionMark::Selected);
    rig.scene->SetEditorSelection(other, EditorSelectionMark::Selected);
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.adds.Size() == 2);
    const auto outlineOf = [](uint32 flags) noexcept {
        return flags & render::RenderInstanceEditorOutlineMask;
    };
    const uint32 first = outlineOf(frame.packets[0].changes.adds[0].desc.flags);
    CHECK(first != outlineOf(frame.packets[0].changes.adds[1].desc.flags));
    rig.connection->Commit(true);

    // SelectedComponent는 Actor의 묶음에서 자기 묶음으로 옮긴다. 컴포넌트가 하나뿐이면 빈 번호를
    // 그대로 다시 받고 색도 같으므로 보낼 것이 없다.
    rig.scene->SetEditorSelection(mesh, EditorSelectionMark::SelectedComponent);
    CHECK(rig.scene->GetEditorSelection(mesh) == EditorSelectionMark::SelectedComponent);
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.flagUpdates.IsEmpty());
    rig.connection->Commit(true);
    REQUIRE(rig.Settle());
}

// 외곽선이 없는 컴포넌트(광원)는 번호를 쓰지 않는다: 메시 사이에 광원을 번호 수만큼 골라도 두
// 메시의 번호가 겹치지 않는다. 표시는 그대로 남는다(고른 동안 자기 선을 그린다).
TEST(WorldIntegration_RenderSceneEditorSelectionIconsTakeNoOutline) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    rig.resources.meshReady = true;
    rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
    ObjectHandle actors[2];
    const ObjectHandle first = rig.AddMesh(actors[0]);
    const ObjectHandle second = rig.AddMesh(actors[1]);
    REQUIRE((!first.IsNull() && !second.IsNull()));
    rig.scene->SetEditorSelection(first, EditorSelectionMark::Selected);
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.adds.Size() == 2);
    uint32 firstOutline = 0;
    for (const render::RenderInstanceAdd& add : frame.packets[0].changes.adds) {
        if ((add.desc.flags & render::RenderInstanceEditorSelected) != 0) {
            firstOutline = add.desc.flags & render::RenderInstanceEditorOutlineMask;
        }
    }

    rig.connection->Commit(true);

    // 첫 메시가 번호 하나를 가졌으므로 나머지 번호 수만큼 광원을 고른다.
    ObjectHandle light;
    for (uint32 index = 1; index < render::RenderInstanceEditorOutlineCount; ++index) {
        light = rig.AddLight<PointLightComponent>();
        REQUIRE(!light.IsNull());
        rig.scene->SetEditorSelection(light, EditorSelectionMark::Selected);
    }

    CHECK(rig.scene->GetEditorSelection(light) == EditorSelectionMark::Selected);
    REQUIRE(rig.Frame(frame));
    rig.connection->Commit(true);

    rig.scene->SetEditorSelection(second, EditorSelectionMark::Selected);
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.flagUpdates.Size() == 1);
    CHECK((frame.packets[0].changes.flagUpdates[0].flags &
           render::RenderInstanceEditorOutlineMask) != firstOutline);
    rig.connection->Commit(true);
    REQUIRE(rig.Settle());
}

} // namespace render_scene_editor_selection_tests_file
