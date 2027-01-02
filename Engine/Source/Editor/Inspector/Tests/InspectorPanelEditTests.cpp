#include <Base/Compiler.h>

// Inspector 패널의 컴포넌트 편집 시험이다(Docs/Design/RocksStrata 47.6절 — 창 없이): 더하기(고른
// 것 아래에 더하고 이름 편집이 열림·Enter로 확정), 잠긴 탭의 더하기, F2·Delete 키, 이름 검사 글,
// 끌어서 부착·거부 글·되돌리기, 두 번 누르기의 맞추기 요청, 받지 않은 키의 전달, Tryout·여러
// Actor·WorldSettings에서 꺼짐, 문맥 메뉴.
#if ROCKS_WITH_EDITOR_DATA

#include "../Private/ComponentTree/ComponentCatalogEntry.h"
#include "../Private/ComponentTree/ComponentTreeDragOperation.h"
#include "../Private/ComponentTree/ComponentTreeRow.h"
#include "../Private/InspectorNameArea.h"
#include "InspectorPanelTestSupport.h"

#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/ActorRename.h>
#include <EditorBackend/WorldEditing/ComponentActions.h>
#include <EditorBackend/WorldEditing/EditorWorldSourceListener.h>
#include <EditorFramework/Shell/LevelViewportKeys.h>
#include <EditorFramework/Shell/ShellTryoutState.h>
#include <Input/InputEvent.h>
#include <ToolElements/Controls/ActionButton.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <UiCore/DragEvent.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>

using namespace rocks;

namespace inspector_panel_edit_tests_file {

using editor::ActorRename;
using editor::ComponentActions;
using editor::ComponentCatalogEntry;
using editor::ComponentTreeDragOperation;
using editor::ComponentTreeRow;
using editor::ComponentTreeView;
using editor::inspector_panel_test::AssetEnv;
using editor::inspector_panel_test::InspectorPanelScene;
using inspector_test_fixture::InspectorTestShaper;

namespace {

constexpr Vec2 PanelEditViewSize{360.0f, 700.0f};
constexpr double PanelEditFrameSeconds = 1.0 / 60.0;
// 이름 편집이 열리기를 기다리는 프레임 수다(트리가 기다리는 상한보다 크다).
constexpr int32 PanelEditOpenFrames = 10;

struct PanelEditTryout final : editor::ShellTryoutState {
    bool IsTryoutInProgress() const noexcept override {
        return inProgress;
    }

    bool inProgress = false;
};

// 맞추기 요청을 세고 마지막 대상을 적는다(대상이 하나가 아니면 null).
struct PanelEditFrameRequests final : editor::EditorWorldSourceListener {
    void OnWorldReleasing(editor::EditorWorldSource&) noexcept override {
    }

    void OnWorldChanged(editor::EditorWorldSource&) noexcept override {
    }

    void OnFrameRequested(editor::EditorWorldSource&,
                          Span<const ObjectHandle> objects) noexcept override {
        ++requests;
        last = objects.Size() == 1 ? objects[0] : ObjectHandle{};
    }

    int32 requests = 0;
    ObjectHandle last;
};

// 창 없는 앱에 놓은 패널이다. 소멸: 앱 → 패널.
struct PanelEditScene {
    explicit PanelEditScene(AssetEnv& env) noexcept
        : allocator(env.allocator), setup(env), app(env.allocator) {
        app.SetClock(clock.Function());
    }

    ~PanelEditScene() {
        app.Shutdown();
        if (listening) {
            setup.scene.levels->RemoveListener(frames);
        }
    }

    bool Start(AssetEnv& env) noexcept {
        keys.SetReceiver(editor::LevelViewportKeys::Receiver::CreateLambda(
            [this](const ui::KeyChord& chord, bool) noexcept {
                lastKey = chord.key;
                return chord.key == input::Key::W;
            }));
        if (!setup.RegisterGeneric() ||
            !setup.Start(env,
                         {.commands = &setup.commands, .tryout = &tryout, .levelKeys = &keys}) ||
            !setup.OpenLevel() || !setup.scene.levels->AddListener(frames)) {
            return false;
        }

        listening = true;
        const ObjectHandle one[] = {setup.first};
        if (!setup.Select(one)) {
            return false;
        }

        // 메뉴 층을 받는 것은 창의 Overlay다.
        auto overlay = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        if (!overlay || !overlay.Value()->TryAddChild(setup.panel)) {
            return false;
        }

        app.SetRoot(overlay.Value());
        Frame();
        return true;
    }

    void Frame() noexcept {
        clock.Advance(PanelEditFrameSeconds);
        app.BeginFrame();
        // 끌기 경로를 찾는 hit 표는 그리기 갱신이 만든다.
        CHECK(app.UpdatePaintCache(ui::Geometry::Root(PanelEditViewSize, {}), 1).IsOk());
    }

    ComponentTreeView& Tree() noexcept {
        return *setup.panel->Components();
    }

    ComponentTreeRow* Row(ObjectHandle object) noexcept {
        const uint32 item = Tree().Model().FindByObject(object);
        return item != editor::ComponentTreeNoItem ? Tree().RowFor(Tree().Model().Item(item).key)
                                                   : nullptr;
    }

    // object 행의 이름 편집이 열릴 때까지 프레임을 돌린다.
    ui::InlineEditableText* WaitEditor(ObjectHandle object) noexcept {
        for (int32 frame = 0; frame < PanelEditOpenFrames; ++frame) {
            Frame();
            ComponentTreeRow* row = Row(object);
            if (row != nullptr && row->Editor() != nullptr && row->Editor()->IsInEditMode()) {
                return row->Editor();
            }
        }

        return nullptr;
    }

    void Press(input::Key key) noexcept {
        CHECK(app.RouteKey(0, input::InputEvent::KeyDown(key)).IsOk());
        CHECK(app.RouteKey(0, input::InputEvent::KeyUp(key)).IsOk());
        Frame();
    }

    void PressDuplicate() noexcept {
        CHECK(app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftControl)).IsOk());
        Press(input::Key::D);
        CHECK(app.RouteKey(0, input::InputEvent::KeyUp(input::Key::LeftControl)).IsOk());
    }

    // 편집 칸의 글을 모두 바꾸고 Enter를 누른다(편집은 모두 고른 채 열린다).
    void TypeAndCommit(StringView text) noexcept {
        for (const char letter : text) {
            CHECK(app.RouteKey(0, input::InputEvent::Text(static_cast<uint32>(letter))).IsOk());
        }

        Press(input::Key::Enter);
    }

    Vec2 CenterOf(ObjectHandle object) noexcept {
        const ComponentTreeRow* row = Row(object);
        CHECK(row != nullptr);
        return row != nullptr ? row->GetGeometry().render.Apply(row->GetGeometry().size * 0.5f)
                              : Vec2{};
    }

    void Click(ObjectHandle object, uint8 clicks = 1,
               input::MouseButton button = input::MouseButton::Left) noexcept {
        const Vec2 at = CenterOf(object);
        CHECK(app.RoutePointer({.type = ui::PointerEventType::Down,
                                .position = at,
                                .button = button,
                                .clickCount = clicks})
                  .IsOk());
        CHECK(app.RoutePointer({.type = ui::PointerEventType::Up, .position = at, .button = button})
                  .IsOk());
        Frame();
    }

    ui::InlineEditableText& NameEditor() noexcept {
        return *setup.panel->View()->NameArea()->NameEditor();
    }

    // 이름 줄의 이름을 한 번 누른다.
    void ClickName() noexcept {
        const ui::Geometry& geometry = NameEditor().GetGeometry();
        const Vec2 at =
            geometry.render.Apply({editor::InspectorNameBefore, geometry.size.y * 0.5f});
        CHECK(app.RoutePointer({.type = ui::PointerEventType::Down, .position = at}).IsOk());
        CHECK(app.RoutePointer({.type = ui::PointerEventType::Up, .position = at}).IsOk());
        Frame();
    }

    bool ActorLabelIs(ObjectHandle actor, StringView expected) noexcept {
        auto same = setup.Level().With<Actor>(
            actor, [expected](Actor& value) noexcept { return value.Label() == expected; });
        return same && same.Value();
    }

    bool LabelIs(ObjectHandle component, StringView expected) noexcept {
        auto same = setup.Level().With<Component>(
            component, [expected](Component& value) noexcept { return value.Label() == expected; });
        return same && same.Value();
    }

    ObjectHandle ParentOf(ObjectHandle component) noexcept {
        auto parent = setup.Level().With<SceneComponent>(
            component, [](SceneComponent& value) noexcept { return value.Parent(); });
        return parent ? parent.Value() : ObjectHandle{};
    }

    // 패널이 SceneComponent를 더하고 만든 핸들을 돌려준다(패널이 고른다).
    ObjectHandle AddScene() noexcept {
        ComponentCatalogEntry entry;
        entry.type = ObjectTypeIdOf<SceneComponent>();
        setup.panel->AddComponent(entry);
        const Span<const ObjectHandle> picked = Tree().Picked();
        return picked.Size() == 1 ? picked[0] : ObjectHandle{};
    }

    // 더한 뒤 열린 이름 편집을 닫는다.
    ObjectHandle AddSceneQuiet() noexcept {
        const ObjectHandle added = AddScene();
        ui::InlineEditableText* editor = WaitEditor(added);
        CHECK(editor != nullptr);
        if (editor != nullptr) {
            editor->CancelEditMode();
        }

        Frame();
        return added;
    }

    bool AddShown() const noexcept {
        return setup.panel->AddButton()->GetVisibility() == ui::Visibility::Visible;
    }

    Allocator& allocator;
    PanelEditTryout tryout;
    PanelEditFrameRequests frames;
    editor::LevelViewportKeys keys;
    input::Key lastKey = input::Key::None;
    InspectorPanelScene setup;
    ui::ManualClock clock;
    ui::Application app;
    bool listening = false;
};

} // namespace

TEST(InspectorPanelEdit_AddOpensNameAndRenames) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PanelEditScene scene(env);
    REQUIRE(scene.Start(env));
    CHECK(scene.AddShown());
    editor::TransactionHistory& history = scene.setup.Document().History();

    // 고른 SceneComponent 아래에 더하고 고른다.
    scene.setup.PickRow(scene.setup.child);
    const ObjectHandle added = scene.AddScene();
    REQUIRE(!added.IsNull());
    CHECK(scene.ParentOf(added) == scene.setup.child);
    const ObjectHandle selection[] = {scene.setup.first, added};
    CHECK(scene.setup.SelectionIs(selection));

    // 이름 편집이 만든 이름으로 열린다. 이름 없는 child가 "Scene"으로 보이므로 다음 번호다. 쓰고
    // Enter면 기록 하나다.
    ui::InlineEditableText* editor = scene.WaitEditor(added);
    REQUIRE(editor != nullptr);
    CHECK(scene.LabelIs(added, "Scene1"));
    const usize records = history.UndoCount();
    scene.TypeAndCommit("Handle");
    CHECK(scene.LabelIs(added, "Handle"));
    CHECK(history.UndoCount() == records + 1);
    CHECK(history.NextUndoTitle() == ComponentActions::RenameTitle);
    REQUIRE(scene.Row(added) != nullptr);
    REQUIRE(scene.Row(added)->Editor() != nullptr);
    CHECK(scene.Row(added)->Editor()->GetText() == StringView("Handle"));

    // 되돌리면 앞 이름이고, 한 번 더면 컴포넌트가 없다.
    REQUIRE(history.Undo());
    CHECK(scene.LabelIs(added, "Scene1"));
    REQUIRE(history.Undo());
    CHECK(scene.Tree().Model().FindByObject(added) == editor::ComponentTreeNoItem);
}

TEST(InspectorPanelEdit_LockedAddKeepsEditorSelection) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PanelEditScene scene(env);
    REQUIRE(scene.Start(env));
    REQUIRE(scene.setup.panel->View()->SetLocked(true));
    const ObjectHandle other[] = {scene.setup.second};
    REQUIRE(scene.setup.Select(other));

    const ObjectHandle added = scene.AddScene();
    REQUIRE(!added.IsNull());
    CHECK(scene.ParentOf(added) == scene.setup.root);
    CHECK(scene.setup.SelectionIs(other));
    CHECK(scene.Tree().Actor() == scene.setup.first);
    CHECK(scene.setup.panel->View()->IsLocked());
    CHECK(scene.setup.panel->View()->TargetCount() == 1u);
    CHECK(scene.WaitEditor(added) != nullptr);
}

TEST(InspectorPanelEdit_KeysRenameDeleteAndRelay) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PanelEditScene scene(env);
    REQUIRE(scene.Start(env));
    const ObjectHandle added = scene.AddSceneQuiet();
    REQUIRE(!added.IsNull());

    // 클래스가 선언하지 않은 컴포넌트만 이름을 바꾸고 지운다. Actor 행은 F2·Delete가 꺼진다.
    scene.Click(scene.setup.first);
    CHECK(!scene.Tree().CanRename());
    CHECK(!scene.Tree().CanDelete());

    // F2로 이름을 바꾼다. 같은 이름을 쓰는 다른 것이 있으면 확정되지 않는다.
    const ObjectHandle second = scene.AddSceneQuiet();
    REQUIRE(!second.IsNull());
    scene.Click(second);
    REQUIRE(scene.Tree().CanRename());
    scene.Press(input::Key::F2);
    ui::InlineEditableText* editor = scene.WaitEditor(second);
    REQUIRE(editor != nullptr);
    scene.TypeAndCommit("Scene");
    CHECK(scene.LabelIs(second, "Scene2"));
    CHECK(editor->IsInEditMode());
    scene.Press(input::Key::Escape);
    CHECK(!editor->IsInEditMode());
    CHECK(scene.LabelIs(second, "Scene2"));

    // 받지 않은 키는 레벨 viewport로 간다.
    scene.Click(second);
    scene.lastKey = input::Key::None;
    scene.Press(input::Key::W);
    CHECK(scene.lastKey == input::Key::W);

    // Delete가 지우고 남은 것을 고른다. 트리가 쓴 키는 viewport로 가지 않는다.
    scene.lastKey = input::Key::None;
    scene.Press(input::Key::Delete);
    CHECK(scene.lastKey == input::Key::None);
    CHECK(scene.Tree().Model().FindByObject(second) == editor::ComponentTreeNoItem);
    CHECK(scene.Tree().Model().FindByObject(added) != editor::ComponentTreeNoItem);
    CHECK(scene.setup.Document().History().NextUndoTitle() == ComponentActions::DeleteTitle);
}

// Ctrl+D가 고른 컴포넌트를 복제하고 이름 편집을 연다. 여럿이면 이름 편집을 열지 않고 사본을
// 고른다. Actor 행만 골랐으면 키가 레벨 viewport로 간다.
TEST(InspectorPanelEdit_KeyDuplicates) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PanelEditScene scene(env);
    REQUIRE(scene.Start(env));
    editor::TransactionHistory& history = scene.setup.Document().History();
    const ObjectHandle added = scene.AddSceneQuiet();
    REQUIRE(!added.IsNull());
    CHECK(scene.LabelIs(added, "Scene1"));

    scene.Click(scene.setup.first);
    CHECK(!scene.Tree().CanDuplicate());
    scene.lastKey = input::Key::None;
    scene.PressDuplicate();
    CHECK(scene.lastKey == input::Key::D);

    scene.Click(added);
    REQUIRE(scene.Tree().CanDuplicate());
    const usize records = history.UndoCount();
    const uint32 items = scene.Tree().Model().ItemCount();
    scene.lastKey = input::Key::None;
    scene.PressDuplicate();
    CHECK(scene.lastKey != input::Key::D);
    REQUIRE(scene.Tree().Picked().Size() == 1u);
    const ObjectHandle copy = scene.Tree().Picked()[0];
    CHECK(copy != added);
    CHECK(scene.Tree().Model().ItemCount() == items + 1);
    CHECK(scene.ParentOf(copy) == scene.ParentOf(added));
    const ObjectHandle selection[] = {scene.setup.first, copy};
    CHECK(scene.setup.SelectionIs(selection));
    CHECK(history.UndoCount() == records + 1);
    CHECK(history.NextUndoTitle() == StringView("Duplicate Component"));
    ui::InlineEditableText* editor = scene.WaitEditor(copy);
    REQUIRE(editor != nullptr);
    CHECK(editor->GetText() == StringView("Scene2"));
    scene.TypeAndCommit("Twin");
    CHECK(scene.LabelIs(copy, "Twin") && scene.LabelIs(added, "Scene1"));

    // 여럿이면 사본을 모두 고르고 이름 편집은 열지 않는다.
    const ObjectHandle both[] = {scene.setup.first, added, copy};
    REQUIRE(scene.setup.Select(both));
    scene.Frame();
    REQUIRE(scene.Tree().Picked().Size() == 2u && scene.Tree().CanDuplicate());
    scene.Tree().DuplicatePicked();
    REQUIRE(scene.Tree().Picked().Size() == 2u);
    const ObjectHandle firstCopy = scene.Tree().Picked()[0];
    CHECK(firstCopy != added && scene.LabelIs(firstCopy, "Scene2"));
    CHECK(scene.LabelIs(scene.Tree().Picked()[1], "Twin1"));
    CHECK(scene.WaitEditor(firstCopy) == nullptr);
    CHECK(scene.Tree().Model().ItemCount() == items + 3);
    REQUIRE(history.Undo());
    CHECK(scene.Tree().Model().ItemCount() == items + 1);
}

// 잠긴 탭은 자기 Actor 안에 복제하고 자기 고름만 바꾼다. Tryout 중에는 하지 않는다.
TEST(InspectorPanelEdit_LockedDuplicateKeepsEditorSelection) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PanelEditScene scene(env);
    REQUIRE(scene.Start(env));
    REQUIRE(scene.setup.panel->View()->SetLocked(true));
    const ObjectHandle other[] = {scene.setup.second};
    REQUIRE(scene.setup.Select(other));
    scene.Frame();
    scene.Click(scene.setup.child);
    scene.tryout.inProgress = true;
    CHECK(!scene.Tree().CanDuplicate());
    // 꺼져 있어도 키가 viewport로 가지 않는다. 가면 편집기 선택(second)을 복제하거나 지운다.
    scene.lastKey = input::Key::None;
    scene.PressDuplicate();
    CHECK(scene.lastKey != input::Key::D);
    scene.Press(input::Key::Delete);
    CHECK(scene.lastKey != input::Key::Delete);
    scene.Press(input::Key::W);
    CHECK(scene.lastKey == input::Key::W);
    scene.tryout.inProgress = false;
    REQUIRE(scene.Tree().CanDuplicate());
    scene.PressDuplicate();
    REQUIRE(scene.Tree().Picked().Size() == 1u);
    const ObjectHandle copy = scene.Tree().Picked()[0];
    CHECK(copy != scene.setup.child && scene.ParentOf(copy) == scene.setup.root);
    CHECK(scene.setup.SelectionIs(other));
    CHECK(scene.Tree().Actor() == scene.setup.first);
    CHECK(scene.setup.panel->View()->IsLocked());
    CHECK(scene.setup.panel->View()->TargetCount() == 1u);
    CHECK(scene.WaitEditor(copy) != nullptr);
}

TEST(InspectorPanelEdit_DoubleClickFramesRow) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PanelEditScene scene(env);
    REQUIRE(scene.Start(env));
    scene.Click(scene.setup.child);
    CHECK(scene.frames.requests == 0);
    scene.Click(scene.setup.child, 2);
    CHECK(scene.frames.requests == 1);
    CHECK(scene.frames.last == scene.setup.child);
    const ObjectHandle selection[] = {scene.setup.first, scene.setup.child};
    CHECK(scene.setup.SelectionIs(selection));
    scene.Click(scene.setup.first);
    scene.Click(scene.setup.first, 2);
    CHECK(scene.frames.requests == 2);
    CHECK(scene.frames.last == scene.setup.first);
}

// 잠긴 탭은 편집기 선택이 아니라 자기 Actor의 것에 맞추고 지운다.
TEST(InspectorPanelEdit_LockedFramesAndDeletesOwnRow) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PanelEditScene scene(env);
    REQUIRE(scene.Start(env));
    REQUIRE(scene.setup.panel->View()->SetLocked(true));
    const ObjectHandle other[] = {scene.setup.second};
    REQUIRE(scene.setup.Select(other));
    scene.Frame();

    scene.Click(scene.setup.child);
    scene.Click(scene.setup.child, 2);
    CHECK(scene.frames.requests == 1);
    CHECK(scene.frames.last == scene.setup.child);
    CHECK(scene.setup.SelectionIs(other));

    REQUIRE(scene.Tree().CanDelete());
    scene.Press(input::Key::Delete);
    CHECK(scene.Tree().Model().FindByObject(scene.setup.child) == editor::ComponentTreeNoItem);
    CHECK(scene.Tree().Actor() == scene.setup.first);
    CHECK(scene.setup.panel->View()->IsLocked());
    CHECK(scene.setup.SelectionIs(other));
}

TEST(InspectorPanelEdit_DragAttachesAndExplains) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PanelEditScene scene(env);
    REQUIRE(scene.Start(env));
    scene.Click(scene.setup.first);
    const ObjectHandle first = scene.AddSceneQuiet();
    scene.Click(scene.setup.first);
    const ObjectHandle second = scene.AddSceneQuiet();
    REQUIRE(!first.IsNull() && !second.IsNull());
    REQUIRE(scene.ParentOf(second) == scene.setup.root);

    auto shaper = SharedPtr<InspectorTestShaper>::TryMake(env.allocator, env.allocator);
    REQUIRE(shaper);
    const auto drag = [&](ObjectHandle dragged) noexcept {
        auto operation = SharedPtr<ComponentTreeDragOperation>::TryMake(
            env.allocator, env.allocator, shaper.Value());
        const ObjectHandle one[] = {dragged};
        CHECK(operation && operation.Value()->Initialize(one, Text::FromValue("Dragged")));
        ui::DragEvent event;
        if (operation) {
            event.operation = operation.Value();
        }

        return event;
    };
    const auto keyOf = [&](ObjectHandle object) noexcept {
        const ComponentTreeView& tree = scene.Tree();
        const uint32 item = tree.Model().FindByObject(object);
        CHECK(item != editor::ComponentTreeNoItem);
        return item != editor::ComponentTreeNoItem ? tree.Model().Item(item).key : uint64{0};
    };

    // 자기 위는 거부하고 아무것도 바꾸지 않는다.
    editor::TransactionHistory& history = scene.setup.Document().History();
    const usize records = history.UndoCount();
    const ui::DragEvent moving = drag(second);
    CHECK(scene.Tree().DragOverRow(keyOf(second), moving) == ui::DragOverReply::Reject);
    CHECK(scene.Tree().DropOnRow(keyOf(second), moving));
    CHECK(history.UndoCount() == records);

    // 다른 SceneComponent 위에 놓으면 붙는다.
    CHECK(scene.Tree().DragOverRow(keyOf(first), moving) == ui::DragOverReply::Accept);
    CHECK(scene.ParentOf(second) == scene.setup.root);
    CHECK(scene.Tree().DropOnRow(keyOf(first), moving));
    CHECK(scene.ParentOf(second) == first);
    CHECK(history.UndoCount() == records + 1);

    // 자손 위는 거부한다.
    const ui::DragEvent parent = drag(first);
    CHECK(scene.Tree().DragOverRow(keyOf(second), parent) == ui::DragOverReply::Reject);
    CHECK(scene.Tree().DropOnRow(keyOf(second), parent));
    CHECK(history.UndoCount() == records + 1);

    // 루트는 자기 자손 아래로 가지 못한다.
    const ui::DragEvent declared = drag(scene.setup.root);
    CHECK(scene.Tree().DragOverRow(keyOf(first), declared) == ui::DragOverReply::Reject);

    // 지금 부모에 놓으면 떨어져 루트 아래로 간다.
    const ui::DragEvent back = drag(second);
    CHECK(scene.Tree().DragOverRow(keyOf(first), back) == ui::DragOverReply::Accept);
    CHECK(scene.Tree().DropOnRow(keyOf(first), back));
    CHECK(scene.ParentOf(second) == scene.setup.root);
    CHECK(history.NextUndoTitle() == ComponentActions::DetachTitle);

    // 다른 종류의 끌기는 받지 않는다.
    ui::DragEvent foreign;
    CHECK(scene.Tree().DragOverRow(keyOf(first), foreign) == ui::DragOverReply::Unhandled);
    CHECK(!scene.Tree().DropOnRow(keyOf(first), foreign));
}

TEST(InspectorPanelEdit_RowDragStartsFromPointer) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PanelEditScene scene(env);
    REQUIRE(scene.Start(env));
    scene.Click(scene.setup.first);
    const ObjectHandle first = scene.AddSceneQuiet();
    scene.Click(scene.setup.first);
    const ObjectHandle second = scene.AddSceneQuiet();
    REQUIRE(!first.IsNull() && !second.IsNull());

    const Vec2 from = scene.CenterOf(second);
    const Vec2 to = scene.CenterOf(first);
    CHECK(scene.app.RoutePointer({.type = ui::PointerEventType::Down, .position = from}).IsOk());
    CHECK(scene.app.RoutePointer({.type = ui::PointerEventType::Move, .position = to}).IsOk());
    CHECK(scene.app.RoutePointer({.type = ui::PointerEventType::Move, .position = to}).IsOk());
    CHECK(scene.app.RoutePointer({.type = ui::PointerEventType::Up, .position = to}).IsOk());
    scene.Frame();
    CHECK(scene.ParentOf(second) == first);
    const ObjectHandle selection[] = {scene.setup.first, second};
    CHECK(scene.setup.SelectionIs(selection));
}

TEST(InspectorPanelEdit_OffWhenNotEditable) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PanelEditScene scene(env);
    REQUIRE(scene.Start(env));
    const ObjectHandle added = scene.AddSceneQuiet();
    REQUIRE(scene.Tree().CanDelete());

    // Tryout 중에는 단추가 없고 어떤 편집도 하지 않는다.
    scene.tryout.inProgress = true;
    scene.Frame();
    CHECK(!scene.AddShown());
    CHECK(!scene.Tree().CanDelete());
    CHECK(!scene.Tree().CanRename());
    const usize records = scene.setup.Document().History().UndoCount();
    CHECK(scene.AddScene() == added);
    scene.Tree().DeletePicked();
    scene.Tree().BeginRename(added, 0);
    CHECK(scene.WaitEditor(added) == nullptr);
    CHECK(scene.setup.Document().History().UndoCount() == records);
    scene.tryout.inProgress = false;
    scene.Frame();
    CHECK(scene.AddShown());

    // Actor가 하나가 아니거나 WorldSettings면 더하지 않는다.
    const ObjectHandle both[] = {scene.setup.first, scene.setup.second};
    REQUIRE(scene.setup.Select(both));
    scene.Frame();
    CHECK(!scene.AddShown());
    const ObjectHandle settings[] = {
        scene.setup.Level().LevelWorldSettings(scene.setup.scene.levels->Level())};
    REQUIRE(!settings[0].IsNull());
    REQUIRE(scene.setup.Select(settings));
    scene.Frame();
    CHECK(!scene.AddShown());
}

// 이름 줄에서 Actor의 이름을 고친다(47.1절 — UE SObjectNameEditableTextBox).
TEST(InspectorPanelEdit_NameRowRenamesActor) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PanelEditScene scene(env);
    REQUIRE(scene.Start(env));
    editor::TransactionHistory& history = scene.setup.Document().History();
    const usize records = history.UndoCount();

    // 첫 누름은 초점만 준다. 초점이 있을 때 다시 누르면 고친다.
    scene.ClickName();
    CHECK(!scene.NameEditor().IsInEditMode());
    scene.ClickName();
    REQUIRE(scene.NameEditor().IsInEditMode());

    // 이름이 빈 Actor는 타입 이름을 보인다. 바꾸지 않고 확정하면 그것을 이름으로 적지 않는다.
    scene.Press(input::Key::Enter);
    CHECK(!scene.NameEditor().IsInEditMode());
    CHECK(scene.ActorLabelIs(scene.setup.first, ""));
    CHECK(history.UndoCount() == records);

    // 쓰고 Enter면 기록 하나다.
    scene.NameEditor().EnterEditingMode(0);
    scene.TypeAndCommit("Gate");
    CHECK(scene.ActorLabelIs(scene.setup.first, "Gate"));
    CHECK(scene.ActorLabelIs(scene.setup.second, ""));
    CHECK(history.UndoCount() == records + 1);
    CHECK(history.NextUndoTitle() == ActorRename::OneTitle);
    scene.Frame();
    CHECK(scene.setup.ShownName() == "Gate");

    // 빈 이름은 확정되지 않고, Esc면 원래 이름이다.
    scene.NameEditor().EnterEditingMode(0);
    scene.TypeAndCommit(" ");
    CHECK(scene.NameEditor().IsInEditMode());
    scene.Press(input::Key::Escape);
    CHECK(!scene.NameEditor().IsInEditMode());
    CHECK(scene.ActorLabelIs(scene.setup.first, "Gate"));
    CHECK(scene.setup.ShownName() == "Gate");
    CHECK(history.UndoCount() == records + 1);

    // 되돌리면 이름 줄도 돌아간다.
    REQUIRE(history.Undo());
    scene.Frame();
    scene.Frame();
    CHECK(scene.ActorLabelIs(scene.setup.first, ""));
    CHECK(scene.setup.ShownName() != "Gate");
}

TEST(InspectorPanelEdit_NameRowRenamesMany) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PanelEditScene scene(env);
    REQUIRE(scene.Start(env));
    const ObjectHandle both[] = {scene.setup.first, scene.setup.second};
    REQUIRE(scene.setup.Select(both));
    scene.Frame();
    CHECK(scene.setup.ShownName() == "2 objects");
    CHECK(scene.NameEditor().GetText() == StringView());
    REQUIRE(!scene.NameEditor().IsReadOnly());

    // 모두 같은 이름이 되고 기록은 하나다. 이름이 같으면 이름 칸에 보인다.
    editor::TransactionHistory& history = scene.setup.Document().History();
    const usize records = history.UndoCount();
    scene.NameEditor().EnterEditingMode(0);
    scene.TypeAndCommit("Post");
    CHECK(scene.ActorLabelIs(scene.setup.first, "Post"));
    CHECK(scene.ActorLabelIs(scene.setup.second, "Post"));
    CHECK(history.UndoCount() == records + 1);
    CHECK(history.NextUndoTitle() == ActorRename::ManyTitle);
    scene.Frame();
    CHECK(scene.NameEditor().GetText() == StringView("Post"));
    CHECK(scene.setup.ShownName() == "2 objects");

    // 이름을 바꿀 수 없는 것이 섞이면 읽기 전용이다.
    const ObjectHandle settings =
        scene.setup.Level().LevelWorldSettings(scene.setup.scene.levels->Level());
    REQUIRE(!settings.IsNull());
    const ObjectHandle mixed[] = {scene.setup.first, settings};
    REQUIRE(scene.setup.Select(mixed));
    scene.Frame();
    CHECK(scene.NameEditor().IsReadOnly());
    CHECK(!ActorRename::CanRename(scene.setup.Level(), settings));

    // Tryout 중에는 고치던 이름도 적지 않는다.
    REQUIRE(scene.setup.Select(both));
    scene.Frame();
    scene.NameEditor().EnterEditingMode(0);
    scene.tryout.inProgress = true;
    scene.TypeAndCommit("Late");
    CHECK(scene.ActorLabelIs(scene.setup.first, "Post"));
    scene.tryout.inProgress = false;
}

// 이름 줄과 트리 바탕의 자리다(UE SActorDetails 10·4, ComponentsBox 2, SCSEditor.Background 4).
TEST(InspectorPanelEdit_NameRowAndTreeSpacing) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PanelEditScene scene(env);
    REQUIRE(scene.Start(env));
    const ui::Element& name = *scene.setup.panel->View()->NameArea();
    const Vec2 nameAt = name.GetGeometry().render.Apply({});
    CHECK(nameAt.x == 10.0f);
    CHECK(nameAt.y == 4.0f);
    CHECK(name.GetGeometry().size.x == PanelEditViewSize.x - 10.0f);

    const ui::Geometry& tree = scene.Tree().GetGeometry();
    CHECK(tree.render.Apply({}).y == 4.0f + name.GetGeometry().size.y);
    ComponentTreeRow* row = scene.Row(scene.setup.first);
    REQUIRE(row != nullptr);
    const Vec2 rowAt = row->GetGeometry().render.Apply({});
    CHECK(rowAt.x == 2.0f + 4.0f);
    CHECK(rowAt.y == tree.render.Apply({}).y + 4.0f + 4.0f);

    // Actor 행의 뒤 글은 이름에서 4 떨어진다.
    REQUIRE(row->Note()->GetVisibility() != ui::Visibility::Collapsed);
    CHECK(row->Note()->GetText() == StringView("(Instance)"));
    const ui::Geometry& label = row->Label()->GetGeometry();
    CHECK(row->Note()->GetGeometry().render.Apply({}).x ==
          label.render.Apply({}).x + row->Label()->GetDesiredSize().x + 4.0f);
    CHECK(scene.Row(scene.setup.child)->Note()->GetVisibility() == ui::Visibility::Collapsed);
}

TEST(InspectorPanelEdit_ContextMenuOpensOnRows) {
    AssetEnv env;
    REQUIRE(env.Ready());
    PanelEditScene scene(env);
    REQUIRE(scene.Start(env));
    const ObjectHandle added = scene.AddSceneQuiet();
    scene.Click(scene.setup.first);
    REQUIRE(scene.Tree().ContextMenu() != nullptr);

    // 오른쪽 누름은 그 행을 고르고 메뉴를 연다.
    scene.Click(added, 1, input::MouseButton::Right);
    CHECK(scene.Tree().ContextMenu()->IsOpen());
    REQUIRE(scene.Tree().Picked().Size() == 1u);
    CHECK(scene.Tree().Picked()[0] == added);
    scene.Tree().ContextMenu()->Close();
    CHECK(!scene.Tree().ContextMenu()->IsOpen());
}

} // namespace inspector_panel_edit_tests_file

#endif
