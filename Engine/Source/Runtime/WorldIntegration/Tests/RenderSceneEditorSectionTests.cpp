#include "RenderSceneTestSupport.h"
#include "SkinnedMeshTestSupport.h"

#include <Core/Memory/SystemAllocator.h>
#include <RenderBase/RenderLane.h>
#include <TestSupport/Test.h>
#include <World/World.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

// 편집 섹션 보기 송신 시험이다(Docs/Design/Renderer 49.10절 SP-RN2d): 격리·숨김·강조 값이 지금
// 메시의 섹션 상태로 풀려 추가나 갱신에 실리고(받아들여지지 않으면 다시), 선택 표시와 따로 남으며,
// LOD가 바뀌면 새 섹션 목록으로 다시 푼다.
using namespace rocks;

namespace render_scene_editor_section_tests_file {

using namespace rocks::test::render_scene_test_support;
using rocks::test::skinned_mesh_component_tests_file::HeroAsset;
using rocks::test::skinned_mesh_component_tests_file::SkinnedAssets;

namespace {

constexpr uint8 Hidden = render::RenderSectionHidden;
constexpr uint8 NotOutlined = render::RenderSectionNotOutlined;
constexpr uint32 SelectionBits =
    render::RenderInstanceEditorSelected | render::RenderInstanceEditorSubdued;

const render::SceneChangeList& Changes(const RenderSceneFrame& frame) noexcept {
    return frame.packets[0].changes;
}

// 상태가 세 섹션의 값과 같은가다(값이 모두 0이면 목록이 비어 있어야 한다).
bool States(Span<const uint8> states, uint8 first, uint8 second, uint8 third) noexcept {
    if (first == 0 && second == 0 && third == 0) {
        return states.IsEmpty();
    }

    return states.Size() == 3 && states[0] == first && states[1] == second && states[2] == third;
}

// 섹션 셋(슬롯 0·1·0)인 정적 메시 컴포넌트를 보낸 장면이다.
struct SectionRig {
    SectionRig() noexcept {
        if (!rig.Begin()) {
            return;
        }

        rig.resources.sectionCount = 3;
        rig.resources.sectionSlots[1] = 1;
        component = rig.AddMesh(actor);
        // 두 슬롯 모두 같은 머티리얼이다.
        ready = !component.IsNull() &&
                IsTrue(rig.world->With<StaticMeshComponent>(
                    component, [&](StaticMeshComponent& mesh) noexcept {
                        StaticMeshLoadInfo info(rig.allocator);
                        info.materialSlotCount = 2;
                        return info.renderSlotMaterials.TryPushBack(MaterialAsset).IsOk() &&
                               info.renderSlotMaterials.TryPushBack(MaterialAsset).IsOk() &&
                               mesh.ApplyLoadedMeshInfo(MeshAsset, info).IsOk();
                    }));
        rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
    }

    // 값을 정하고 한 프레임을 만들어 받아들인다(frame에 그 packet이 남는다).
    bool Show(const EditorSectionView& view) noexcept {
        rig.scene->SetEditorSections(component, view);
        if (!rig.Frame(frame)) {
            return false;
        }

        rig.connection->Commit(true);
        return true;
    }

    // 이번 packet이 이 상태의 갱신 하나만 실었는가다.
    bool Sent(uint8 first, uint8 second, uint8 third) const noexcept {
        const render::SceneChangeList& changes = Changes(frame);
        return changes.sectionStateUpdates.Size() == 1 && changes.adds.IsEmpty() &&
               States(changes.sectionStateUpdates[0].states, first, second, third);
    }

    SceneRig rig;
    ObjectHandle actor;
    ObjectHandle component;
    RenderSceneFrame frame;
    bool ready = false;
};

} // namespace

// 네 값과 숨길 목록이 섹션 상태로 풀린다. 메시에 없는 번호를 격리하면 아무 섹션도 그리지 않고,
// 강조하면 외곽선이 없다. 슬롯 강조는 섹션 강조보다 먼저다.
TEST(WorldIntegration_RenderSceneEditorSectionStates) {
    SectionRig scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Show({}));
    REQUIRE(Changes(scene.frame).adds.Size() == 1);
    CHECK(Changes(scene.frame).adds[0].desc.sectionStates.IsEmpty());
    CHECK(Changes(scene.frame).sectionStateUpdates.IsEmpty());

    EditorSectionView view;
    view.isolatedSection = 2;
    REQUIRE(scene.Show(view));
    CHECK(scene.Sent(Hidden, Hidden, 0));
    CHECK(Changes(scene.frame).flagUpdates.IsEmpty());
    view = {};
    view.isolatedMaterial = 0;
    REQUIRE(scene.Show(view));
    CHECK(scene.Sent(0, Hidden, 0));
    view.isolatedSection = 0;
    REQUIRE(scene.Show(view));
    CHECK(scene.Sent(0, Hidden, Hidden));
    view = {};
    view.isolatedSection = 7;
    REQUIRE(scene.Show(view));
    CHECK(scene.Sent(Hidden, Hidden, Hidden));

    view = {};
    view.selectedSection = 1;
    REQUIRE(scene.Show(view));
    CHECK(scene.Sent(NotOutlined, 0, NotOutlined));
    view.selectedMaterial = 0;
    REQUIRE(scene.Show(view));
    CHECK(scene.Sent(0, NotOutlined, 0));
    view = {};
    view.selectedSection = 9;
    REQUIRE(scene.Show(view));
    CHECK(scene.Sent(NotOutlined, NotOutlined, NotOutlined));

    // 숨길 목록은 다른 값과 겹치고 메시에 없는 번호는 무시한다.
    const uint32 hidden[] = {0, 5};
    view = {};
    view.selectedMaterial = 1;
    view.hiddenSections = hidden;
    REQUIRE(scene.Show(view));
    CHECK(scene.Sent(Hidden | NotOutlined, 0, NotOutlined));
    // 기본값은 상태를 지운다(빈 목록).
    REQUIRE(scene.Show({}));
    CHECK(scene.Sent(0, 0, 0));
    CHECK(scene.rig.scene->GetEditorSections(scene.component).IsDefault());
    REQUIRE(scene.Show({}));
    CHECK(Changes(scene.frame).sectionStateUpdates.IsEmpty());
}

// 섹션 번호는 그 번호가 속한 LOD를 그릴 때만 쓴다. 다른 LOD를 그리면 격리·숨김이 없고 강조 외곽선은
// 어느 섹션에도 없다. 슬롯 값은 그대로다.
TEST(WorldIntegration_RenderSceneEditorSectionsApplyToTheirLod) {
    SectionRig scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Show({}));
    const uint32 hidden[] = {2};
    EditorSectionView view;
    view.isolatedSection = 0;
    view.selectedSection = 0;
    view.hiddenSections = hidden;
    view.lod = 0;
    REQUIRE(scene.Show(view));
    CHECK(scene.Sent(0, Hidden | NotOutlined, Hidden | NotOutlined));
    CHECK(scene.rig.scene->GetEditorSections(scene.component).lod == 0);
    view.lod = 1;
    REQUIRE(scene.Show(view));
    CHECK(scene.Sent(NotOutlined, NotOutlined, NotOutlined));
    view.selectedMaterial = 1;
    view.isolatedMaterial = 1;
    REQUIRE(scene.Show(view));
    CHECK(scene.Sent(Hidden | NotOutlined, 0, Hidden | NotOutlined));
    // 섹션 번호가 없으면 LOD만으로는 값이 아니다.
    view = {};
    view.lod = 1;
    CHECK(view.IsDefault());
    REQUIRE(scene.Show(view));
    CHECK(scene.Sent(0, 0, 0));
    CHECK(scene.rig.scene->GetEditorSections(scene.component).lod == -1);
}

// 강조는 선택 표시가 없어도 외곽선 플래그를 켜고, 선택 표시와 따로 남는다. 하위 선택 표시는
// 그대로다.
TEST(WorldIntegration_RenderSceneEditorSectionsKeepSelectionApart) {
    SectionRig scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Show({}));
    RenderSceneSubsystem& subsystem = *scene.rig.scene;
    const auto flags = [&]() noexcept {
        const render::SceneChangeList& changes = Changes(scene.frame);
        return changes.flagUpdates.Size() == 1 ? changes.flagUpdates[0].flags & SelectionBits
                                               : 0xFFFF'FFFFu;
    };

    EditorSectionView view;
    view.selectedSection = 0;
    REQUIRE(scene.Show(view));
    CHECK(flags() == render::RenderInstanceEditorSelected);
    CHECK(subsystem.GetEditorSelection(scene.component) == EditorSelectionMark::None);
    // 섹션만 바꾸면 플래그 갱신이 없다.
    view.selectedSection = 1;
    REQUIRE(scene.Show(view));
    CHECK(Changes(scene.frame).flagUpdates.IsEmpty());
    CHECK(scene.Sent(NotOutlined, 0, NotOutlined));
    // 하위 선택과 합치면 하위 선택색이다. 표시만 바뀌면 섹션 갱신은 없다.
    subsystem.SetEditorSelection(scene.component, EditorSelectionMark::Subdued);
    REQUIRE(scene.Show(view));
    CHECK(flags() == SelectionBits);
    CHECK(Changes(scene.frame).sectionStateUpdates.IsEmpty());
    // 강조를 지워도 선택 표시는 남는다.
    REQUIRE(scene.Show({}));
    CHECK(Changes(scene.frame).flagUpdates.IsEmpty() && scene.Sent(0, 0, 0));
    CHECK(subsystem.GetEditorSelection(scene.component) == EditorSelectionMark::Subdued);
    subsystem.SetEditorSelection(scene.component, EditorSelectionMark::None);
    REQUIRE(scene.Show({}));
    CHECK(flags() == 0);
}

// 강조한 컴포넌트는 외곽선 묶음 하나를 쓴다. 표시한 다른 컴포넌트와 번호가 달라 맞닿아도 사이에
// 외곽선이 있고, 강조를 지우면 그 번호를 다른 묶음이 받는다.
TEST(WorldIntegration_RenderSceneEditorSectionsTakeOwnOutline) {
    SectionRig scene;
    REQUIRE(scene.ready);
    ObjectHandle otherActor;
    const ObjectHandle other = scene.rig.AddMesh(otherActor);
    REQUIRE(!other.IsNull());
    REQUIRE(scene.Show({}));
    const auto outlineOf = [](uint32 flags) noexcept {
        return (flags & render::RenderInstanceEditorOutlineMask) >>
               render::RenderInstanceEditorOutlineShift;
    };

    RenderSceneSubsystem& subsystem = *scene.rig.scene;
    subsystem.SetEditorSelection(other, EditorSelectionMark::Selected);
    EditorSectionView view;
    view.selectedSection = 0;
    REQUIRE(scene.Show(view));
    const Span<const render::RenderInstanceFlagsUpdate> both = Changes(scene.frame).flagUpdates;
    REQUIRE(both.Size() == 2);
    CHECK((both[0].flags & render::RenderInstanceEditorSelected) != 0);
    CHECK((both[1].flags & render::RenderInstanceEditorSelected) != 0);
    CHECK(outlineOf(both[0].flags) + outlineOf(both[1].flags) == 1);

    // 둘 다 지우면 다음 강조는 첫 번호를 받는다.
    subsystem.SetEditorSelection(other, EditorSelectionMark::None);
    REQUIRE(scene.Show({}));
    REQUIRE(Changes(scene.frame).flagUpdates.Size() == 2);
    view.selectedSection = 2;
    REQUIRE(scene.Show(view));
    const Span<const render::RenderInstanceFlagsUpdate> again = Changes(scene.frame).flagUpdates;
    REQUIRE(again.Size() == 1);
    CHECK((again[0].flags & render::RenderInstanceEditorSelected) != 0);
    CHECK(outlineOf(again[0].flags) == 0);
}

// 받아들여지지 않은 갱신은 다시 싣는다. 같은 값은 보내지 않는다(숨길 목록은 내용으로 비교한다).
// 인스턴스를 다시 만들면 추가에 싣고, 사라진 컴포넌트의 값은 지운다.
TEST(WorldIntegration_RenderSceneEditorSectionsResendAndExpire) {
    SectionRig scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Show({}));
    SceneRig& rig = scene.rig;
    const uint32 hidden[] = {1};
    EditorSectionView view;
    view.hiddenSections = hidden;
    rig.scene->SetEditorSections(scene.component, view);
    REQUIRE(rig.Frame(scene.frame));
    CHECK(scene.Sent(0, Hidden, 0));
    rig.connection->Commit(false);
    const uint32 same[] = {1};
    view.hiddenSections = same;
    REQUIRE(scene.Show(view));
    CHECK(scene.Sent(0, Hidden, 0));
    REQUIRE(scene.Show(view));
    CHECK(Changes(scene.frame).sectionStateUpdates.IsEmpty());
    // 준 배열이 바뀌어도 표의 값은 복사본이다.
    REQUIRE(rig.scene->GetEditorSections(scene.component).hiddenSections.Size() == 1);
    CHECK(rig.scene->GetEditorSections(scene.component).hiddenSections.Data() != same);

    const auto setVisible = [&](bool visible) noexcept {
        return rig.world
            ->With<StaticMeshComponent>(
                scene.component,
                [visible](StaticMeshComponent& value) noexcept { value.SetVisibility(visible); })
            .IsOk();
    };
    REQUIRE(setVisible(false));
    REQUIRE(scene.Show(view));
    REQUIRE(setVisible(true));
    REQUIRE(scene.Show(view));
    REQUIRE(Changes(scene.frame).adds.Size() == 1);
    CHECK(States(Changes(scene.frame).adds[0].desc.sectionStates, 0, Hidden, 0));
    CHECK(Changes(scene.frame).sectionStateUpdates.IsEmpty());

    REQUIRE(rig.world->DestroyComponent(scene.component));
    REQUIRE(rig.Frame(scene.frame));
    rig.connection->Commit(true);
    REQUIRE(rig.Frame(scene.frame));
    rig.connection->Commit(true);
    CHECK(rig.scene->GetEditorSections(scene.component).IsDefault());
    // 빈 handle은 무동작이다.
    rig.scene->SetEditorSections(ObjectHandle{}, view);
    CHECK(rig.scene->GetEditorSections(ObjectHandle{}).IsDefault());
    REQUIRE(rig.Settle());
}

// skinned LOD가 바뀌면 메시 교체에 새 LOD의 섹션 → 슬롯 표로 푼 상태를 싣는다(슬롯 강조가
// 이어진다).
TEST(WorldIntegration_RenderSceneEditorSectionsFollowLod) {
    SceneRig rig;
    REQUIRE(rig.Begin());
    SkinnedAssets assets(rig);
    REQUIRE(assets.ready);
    const uint32 firstSlots[] = {0, 1, 0};
    const uint32 lastSlots[] = {1, 0};
    rig.resources.lodSectionSlots[0] = Span<const uint32>(firstSlots);
    rig.resources.lodSectionSlots[1] = Span<const uint32>(firstSlots);
    rig.resources.lodSectionSlots[2] = Span<const uint32>(lastSlots);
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
                   component.ApplyLoadedSkinnedMesh(HeroAsset, lods).IsOk() &&
                   component.SetForcedLodModel(1).IsOk();
        })));
    EditorSectionView view;
    view.selectedMaterial = 1;
    rig.scene->SetEditorSections(mesh, view);
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(Changes(frame).adds.Size() == 1);
    CHECK(States(Changes(frame).adds[0].desc.sectionStates, NotOutlined, 0, NotOutlined));
    CHECK((Changes(frame).adds[0].desc.flags & SelectionBits) ==
          render::RenderInstanceEditorSelected);
    rig.connection->Commit(true);

    REQUIRE(IsTrue(rig.world->With<SkeletalMeshComponent>(
        mesh, [&](SkeletalMeshComponent& component) noexcept {
            return component.SetForcedLodModel(3).IsOk();
        })));
    REQUIRE(rig.Frame(frame));
    REQUIRE(Changes(frame).adds.IsEmpty() && Changes(frame).meshUpdates.Size() == 1);
    const Span<const uint8> states = Changes(frame).meshUpdates[0].sectionStates;
    REQUIRE(states.Size() == 2);
    CHECK(states[0] == 0 && states[1] == NotOutlined);
    CHECK(Changes(frame).sectionStateUpdates.IsEmpty());
    rig.connection->Commit(true);
}

} // namespace render_scene_editor_section_tests_file
