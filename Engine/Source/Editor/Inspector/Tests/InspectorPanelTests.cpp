#include <Base/Compiler.h>

// Inspector 패널 시험이다(Docs/Design/RocksStrata 47장 STD293 — 창 없이): Actor 하나를 고르면
// 컴포넌트 트리가 보이고(여럿·레벨 없음이면 접힘) 트리에서 고르면 편집기 선택이 `[Actor,
// 컴포넌트…]`·기록 하나(제목 UE "Clicking on Component (tree view)")·속성 대상은 컴포넌트, undo가
// 되돌린다. 이름 줄은 늘 소유 Actor다. 잠긴 패널은 편집기 선택을 건드리지 않고, 컴포넌트가
// 더해지면 트리가 따라간다.
#if ROCKS_WITH_EDITOR_DATA

#include "InspectorPanelTestSupport.h"

#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/WorldCommands.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>

using namespace rocks;

namespace inspector_panel_tests_file {

using editor::ComponentTreeView;
using editor::inspector_panel_test::AssetEnv;
using editor::inspector_panel_test::InspectorPanelScene;

namespace {

constexpr StringView PanelTreePickTitle = "Clicking on Component (tree view)";

} // namespace

TEST(InspectorPanel_ShowsTreeForOneActor) {
    AssetEnv env;
    REQUIRE(env.Ready());
    InspectorPanelScene setup(env);
    REQUIRE(setup.Start(env));
    CHECK(!setup.TreeShown());
    REQUIRE(setup.OpenLevel());
    CHECK(!setup.TreeShown());

    const ObjectHandle one[] = {setup.first};
    REQUIRE(setup.Select(one));
    CHECK(setup.TreeShown());
    CHECK(setup.panel->Components()->Model().Actor() == setup.first);
    CHECK(setup.panel->Components()->Model().ItemCount() == 3u);
    CHECK(setup.panel->View()->TargetCount() == 1u);

    const ObjectHandle both[] = {setup.first, setup.second};
    REQUIRE(setup.Select(both));
    CHECK(!setup.TreeShown());
    CHECK(setup.panel->View()->TargetCount() == 2u);

    REQUIRE(setup.Select(one));
    REQUIRE(setup.TreeShown());
    REQUIRE(setup.scene.levels->Close(true));
    CHECK(!setup.TreeShown());
    CHECK(setup.panel->Components()->Model().Actor().IsNull());
}

TEST(InspectorPanel_TreePickSelectsComponents) {
    AssetEnv env;
    REQUIRE(env.Ready());
    InspectorPanelScene setup(env);
    REQUIRE(setup.Start(env));
    REQUIRE(setup.OpenLevel());
    REQUIRE(setup.Level().With<Actor>(
        setup.first, [](Actor& value) noexcept { return value.SetLabel("Main Door"); }));
    const ObjectHandle one[] = {setup.first};
    REQUIRE(setup.Select(one));
    CHECK(setup.ShownName() == StringView("Main Door"));
    editor::TransactionHistory& history = setup.Document().History();
    const usize records = history.UndoCount();

    setup.PickRow(setup.child);
    const ObjectHandle withChild[] = {setup.first, setup.child};
    CHECK(setup.SelectionIs(withChild));
    CHECK(history.UndoCount() == records + 1);
    CHECK(history.NextUndoTitle() == PanelTreePickTitle);
    CHECK(setup.panel->View()->TargetCount() == 1u);
    CHECK(setup.panel->View()
              ->FindField("SceneComponent/Transform/relativeTransform.translation")
              .IsValid());
    // 이름 줄은 소유 Actor 그대로다.
    CHECK(setup.ShownName() == StringView("Main Door"));

    // Actor 행을 고르면 컴포넌트가 풀린다.
    setup.PickRow(setup.first);
    CHECK(setup.SelectionIs(one));

    REQUIRE(history.Undo());
    CHECK(setup.SelectionIs(withChild));
    REQUIRE(history.Undo());
    CHECK(setup.SelectionIs(one));
}

TEST(InspectorPanel_LockedTreeKeepsEditorSelection) {
    AssetEnv env;
    REQUIRE(env.Ready());
    InspectorPanelScene setup(env);
    REQUIRE(setup.Start(env));
    REQUIRE(setup.OpenLevel());
    const ObjectHandle one[] = {setup.first};
    const ObjectHandle other[] = {setup.second};
    REQUIRE(setup.Select(one));
    REQUIRE(setup.panel->View()->SetLocked(true));
    REQUIRE(setup.Select(other));
    CHECK(setup.panel->Components()->Model().Actor() == setup.first);

    setup.PickRow(setup.child);
    CHECK(setup.SelectionIs(other));
    CHECK(setup.panel->View()->IsLocked());
    CHECK(setup.panel->View()->TargetCount() == 1u);
    CHECK(setup.panel->View()
              ->FindField("SceneComponent/Transform/relativeTransform.translation")
              .IsValid());

    // 풀면 지금 선택을 따른다.
    REQUIRE(setup.panel->View()->SetLocked(false));
    CHECK(setup.panel->Components()->Model().Actor() == setup.second);
}

TEST(InspectorPanel_LockSurvivesRemovedComponent) {
    AssetEnv env;
    REQUIRE(env.Ready());
    InspectorPanelScene setup(env);
    REQUIRE(setup.Start(env));
    REQUIRE(setup.OpenLevel());
    const editor::CommandResult added = setup.scene.levels->StructureCommands().AddComponent(
        setup.scene.Header(), setup.first, ObjectTypeIdOf<SceneComponent>());
    REQUIRE(added.IsSuccess());
    const ObjectHandle one[] = {setup.first};
    REQUIRE(setup.Select(one));
    REQUIRE(setup.panel->View()->SetLocked(true));
    setup.PickRow(added.created);
    REQUIRE(setup.panel->Components()->Picked().Size() == 1u);

    // 잠긴 탭이 보던 컴포넌트가 없어져도 Actor가 살아 있으면 잠긴 채 Actor를 보인다.
    REQUIRE(setup.Document().History().Undo()); // 선택 기록
    REQUIRE(setup.Document().History().Undo()); // 컴포넌트 더하기
    CHECK(setup.panel->View()->IsLocked());
    CHECK(setup.panel->Components()->Actor() == setup.first);
    CHECK(setup.panel->Components()->Picked().IsEmpty());
    CHECK(setup.panel->View()->TargetCount() == 1u);
    CHECK(setup.TreeShown());
}

TEST(InspectorPanel_TreeFollowsAddedComponents) {
    AssetEnv env;
    REQUIRE(env.Ready());
    InspectorPanelScene setup(env);
    REQUIRE(setup.Start(env));
    REQUIRE(setup.OpenLevel());
    const ObjectHandle one[] = {setup.first};
    REQUIRE(setup.Select(one));
    const ComponentTreeView& tree = *setup.panel->Components();
    REQUIRE(tree.Model().ItemCount() == 3u);

    const editor::CommandResult added = setup.scene.levels->StructureCommands().AddComponent(
        setup.scene.Header(), setup.first, ObjectTypeIdOf<SceneComponent>());
    REQUIRE(added.IsSuccess());
    CHECK(tree.Model().ItemCount() == 4u);
    CHECK(tree.Model().FindByObject(added.created) != editor::ComponentTreeNoItem);
    REQUIRE(setup.Document().History().Undo());
    CHECK(tree.Model().ItemCount() == 3u);
}

} // namespace inspector_panel_tests_file

#endif
