#include <Base/Compiler.h>

// Inspector 패널 시험이다(Docs/Design/RocksStrata 47장 STD293 — 창 없이): Actor 하나를 고르면
// 컴포넌트 트리가 보이고(여럿·레벨 없음이면 접힘) 트리에서 고르면 편집기 선택이 `[Actor,
// 컴포넌트…]`·기록 하나(제목 UE "Clicking on Component (tree view)")·속성 대상은 컴포넌트, undo가
// 되돌린다. 이름 줄은 늘 소유 Actor다. 잠긴 패널은 편집기 선택을 건드리지 않고, 컴포넌트가
// 더해지면 트리가 따라간다.
#if ROCKS_WITH_EDITOR_DATA

#include "../../EditorBackend/Tests/EditorLevelSessionTestSupport.h"
#include "../Private/ComponentTree/ComponentTreeView.h"
#include "../Private/InspectorActorLayout.h"
#include "../Private/InspectorNameArea.h"
#include "../Private/InspectorPanel.h"
#include "InspectorTestFixture.h"

#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/WorldCommands.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Inspector/InspectorClassLayout.h>
#include <Inspector/InspectorValueEditors.h>
#include <Inspector/InspectorView.h>
#include <TestSupport/Test.h>
#include <UiFramework/Lists/TreeView.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>

using namespace rocks;

namespace inspector_panel_tests_file {

using asset_test::AssetEnv;
using asset_test::FixedId;
using editor::CommandStatus;
using editor::ComponentTreeView;
using editor::InspectorClassLayouts;
using editor::InspectorPanel;
using editor::InspectorPreferences;
using editor::InspectorValueEditors;
using editor::InspectorViewState;
using editor::SelectionMode;
using editor_level_session_test::LevelScene;
using editor_level_session_test::MainLevelId;
using inspector_test_fixture::InspectorTestShaper;

namespace {

constexpr StringView PanelTreePickTitle = "Clicking on Component (tree view)";

// 레벨 장면의 패널과 Actor 둘이다(첫 Actor는 루트와 그 아래 컴포넌트).
struct InspectorPanelScene {
    explicit InspectorPanelScene(AssetEnv& env) noexcept
        : scene(env), editors(env.allocator), layouts(env.allocator), state(env.allocator) {
    }

    ~InspectorPanelScene() {
        panel.Reset();
    }

    bool Start(AssetEnv& env) noexcept {
        auto shaper = SharedPtr<InspectorTestShaper>::TryMake(env.allocator, env.allocator);
        if (!scene.Start(env) || !shaper || !editor::RegisterDefaultValueEditors(editors) ||
            !editor::RegisterDefaultClassLayouts(layouts)) {
            return false;
        }

        auto made = SharedPtr<InspectorPanel>::TryMake(
            env.allocator, env.allocator, *scene.levels, shaper.Value(), ui::Platform{}, editors,
            layouts, editor::InspectorAssetContext{}, StringView("Inspector"), state, preferences);
        if (!made || !made.Value()->Initialize()) {
            return false;
        }

        panel = made.Value();
        return true;
    }

    // 레벨을 열고 Actor를 둔다.
    bool OpenLevel() noexcept {
        if (!scene.levels->Open(FixedId(MainLevelId))) {
            return false;
        }

        first = scene.Spawn();
        second = scene.Spawn();
        if (first.IsNull() || second.IsNull()) {
            return false;
        }

        root = scene.GiveRoot(first);
        auto added = Level().AddComponent<SceneComponent>(first);
        if (root.IsNull() || !added) {
            return false;
        }

        child = added.Value();
        const ObjectHandle under = root;
        return Level()
            .With<SceneComponent>(
                child, [under](SceneComponent& value) noexcept { return value.AttachTo(under); })
            .IsOk();
    }

    World& Level() noexcept {
        return *scene.levels->GetWorld();
    }

    editor::WorldDocument& Document() noexcept {
        return *scene.levels->Document();
    }

    bool Select(Span<const ObjectHandle> handles) noexcept {
        return scene.levels->Commands()
                   .Select(scene.Header(), {.mode = SelectionMode::Replace, .handles = handles})
                   .status == CommandStatus::Success;
    }

    bool SelectionIs(Span<const ObjectHandle> expected) noexcept {
        const Span<const ObjectHandle> actual = Document().Selection().Elements();
        if (actual.Size() != expected.Size()) {
            return false;
        }

        for (usize index = 0; index < actual.Size(); ++index) {
            if (actual[index] != expected[index]) {
                return false;
            }
        }

        return true;
    }

    bool TreeShown() const noexcept {
        return panel->Components()->GetVisibility() == ui::Visibility::Visible;
    }

    // 사용자가 트리에서 그 행 하나만 고른 것과 같다.
    void PickRow(ObjectHandle object) noexcept {
        ComponentTreeView& tree = *panel->Components();
        const uint32 item = tree.Model().FindByObject(object);
        REQUIRE(item != editor::ComponentTreeNoItem);
        auto row = tree.Tree()->FindIndex(tree.Model().Item(item).key);
        REQUIRE(row);
        CHECK(tree.Tree()->NavigateToIndex(row.Value(), 0).IsOk());
    }

    StringView ShownName() const noexcept {
        return panel->View()->NameArea()->NameLabel()->GetText();
    }

    LevelScene scene;
    InspectorValueEditors editors;
    InspectorClassLayouts layouts;
    InspectorViewState state;
    InspectorPreferences preferences;
    SharedPtr<InspectorPanel> panel;
    ObjectHandle first{};
    ObjectHandle second{};
    ObjectHandle root{};
    ObjectHandle child{};
};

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
