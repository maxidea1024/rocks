#include "RenderSceneTestSupport.h"

#include <Core/Memory/SystemAllocator.h>
#include <RenderBase/RenderLane.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>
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

} // namespace render_scene_editor_selection_tests_file
