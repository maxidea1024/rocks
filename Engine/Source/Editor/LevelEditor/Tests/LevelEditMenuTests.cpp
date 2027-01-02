#include "../../../Developer/ToolElements/Tests/ToolElementsTestShaper.h"
#include "../Private/Outliner/OutlinerActions.h"
#include "../Private/Outliner/OutlinerLevelTarget.h"
#include "../Private/Selection/LevelDuplicationNotice.h"
#include "../Private/Selection/LevelEditMenu.h"
#include "LevelEditorModeTestSupport.h"

#include <Base/Compiler.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/Menus/LevelEditorMenuContext.h>
#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Shell/ShellMenuNames.h>
#include <EditorViewport/Modes/EditorModeIds.h>
#include <TestSupport/Test.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Notifications/NotificationItem.h>
#include <UiFramework/Notifications/NotificationList.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Text/TextLabel.h>
#include <World/Actor.generated.h>
#include <World/World.h>

// 주 메뉴 Edit의 Duplicate·Delete와 복제 알림의 시험이다(Docs/Design/RocksStrata/
// 61-DuplicateCommand.ko.md 61.4·61.5절).
#if ROCKS_WITH_EDITOR_DATA

namespace level_edit_menu_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor_session_test;
using namespace rocks::level_viewport_test;

namespace {

// 메뉴와 알림 목록이 있는 창이다.
struct MenuWindow {
    explicit MenuWindow(Allocator& memory) noexcept : allocator(memory), app(memory) {
        auto madeShaper = SharedPtr<ui::test::ToolElementsTestShaper>::TryMake(memory, memory);
        auto madeRoot = SharedPtr<ui::Overlay>::TryMake(memory, memory);
        auto madeAnchor = SharedPtr<ui::MenuAnchor>::TryMake(memory, memory);
        if (!madeShaper || !madeRoot || !madeAnchor) {
            return;
        }

        shaper = madeShaper.Value();
        root = madeRoot.Value();
        anchor = madeAnchor.Value();
        auto madeList =
            SharedPtr<ui::NotificationList>::TryMake(memory, memory, shaper, ui::Platform{});
        if (!madeList || !root->TryAddSlot(anchor, 0) || !root->TryAddSlot(madeList.Value(), 1)) {
            return;
        }

        list = madeList.Value();
        app.SetRoot(root);
        app.SetNotificationList(list);
        app.BeginFrame();
        notifications.Attach(list,
                             EditorNotifications::ShowLogAction::CreateLambda([]() noexcept {}));
        ready = app.UpdatePaintCache(ui::Geometry::Root({800, 600}, {}), 1).IsOk();
    }

    ~MenuWindow() {
        notifications.Detach();
    }

    // Edit 메뉴를 채우고 줄을 rows에 모은다.
    bool Fill(MenuRegistry& menus, LevelEditorMenuContext* level) noexcept {
        rowCount = 0;
        auto context = ui::MenuContext::ForElement(allocator, *root, shaper, *anchor);
        if (!context) {
            return false;
        }

        ui::MenuBuilder builder(context.Value(), anchor.Get());
        MenuFillContext fill;
        if ((level != nullptr && !fill.Add(*level)) ||
            !menus.Fill(ShellEditMenuName, builder, fill)) {
            return false;
        }

        auto made = builder.MakePanel();
        if (!made) {
            return false;
        }

        panel = made.Value();
        Collect(*panel);
        return true;
    }

    void Collect(ui::Element& element) noexcept {
        if (ui::MenuRow* row = ui::ElementCast<ui::MenuRow>(&element)) {
            if (rowCount < MaxRows) {
                rows[rowCount] = row;
            }

            ++rowCount;
            return;
        }

        for (usize index = 0; index < element.ChildCount(); ++index) {
            Collect(*element.ChildAt(index));
        }
    }

    static void Press(ui::MenuRow& row) noexcept {
        const input::InputEvent events[] = {input::InputEvent::KeyDown(input::Key::Enter),
                                            input::InputEvent::KeyUp(input::Key::Enter)};
        for (const input::InputEvent& event : events) {
            (void)row.OnKeyEvent({.input = event,
                                  .chord = {.key = input::Key::Enter},
                                  .action = ui::NavigationAction::Accept});
        }
    }

    static constexpr usize MaxRows = 8;

    Allocator& allocator;
    ui::Application app;
    SharedPtr<ui::TextShaper> shaper;
    SharedPtr<ui::Overlay> root;
    SharedPtr<ui::MenuAnchor> anchor;
    SharedPtr<ui::NotificationList> list;
    SharedPtr<ui::MenuPanel> panel;
    EditorNotifications notifications;
    ui::MenuRow* rows[MaxRows] = {};
    usize rowCount = 0;
    bool ready = false;
};

} // namespace

// 고른 것이 있으면 복제와 지우기가 켜지고 저마다 자기 일을 한다. 잘라내기·복사·붙여넣기는 모드가
// 받을 때만 켜진다. 문맥에 레벨이나 창이 없으면 줄이 없다.
TEST(LevelEditMenu_RunsLevelCommands) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ViewportPanelScene scene(env);
    REQUIRE(scene.Start(env));
    MenuWindow window(env.allocator);
    REQUIRE(window.ready);
    MenuRegistry menus(env.allocator);
    auto owner = menus.CreateOwner("Test");
    REQUIRE(owner);
    REQUIRE(menus.RegisterMenu(owner.Value(), ShellEditMenuName));
    REQUIRE(menus.AddSection(owner.Value(), ShellEditMenuName, {.name = ShellEditHistorySection}));
    ModeScript script(env.allocator);
    EditorModeManager modes(env.allocator);
    ProvideModeServices(modes);
    auto token = RegisterScriptedMode(modes, script, "A", 1);
    REQUIRE(token);
    LevelEditMenu menu(env.allocator);
    REQUIRE(
        menu.Register(menus, owner.Value(),
                      {.commands = &scene.commands, .modes = &modes, .tracker = &scene.tracker}));

    REQUIRE(scene.levels->Open(FixedId(ViewportPanelLevelId)));
    LevelEditorMenuContext context;
    REQUIRE(window.Fill(menus, nullptr));
    CHECK(window.rowCount == 0);
    context.levels = scene.levels.Get();
    REQUIRE(window.Fill(menus, &context));
    CHECK(window.rowCount == 0);
    context.window = window.root.Get();
    context.shaper = window.shaper;
    context.notifications = &window.notifications;
    ViewportPanelTryout tryout;
    context.tryout = &tryout;
    // 줄은 메뉴를 열 때 켜짐을 정하므로 상태를 바꿀 때마다 다시 채운다.
    const auto enabled = [&](bool expected) noexcept {
        return window.Fill(menus, &context) && window.rowCount == 5 &&
               window.rows[3]->IsEnabled() == expected && window.rows[4]->IsEnabled() == expected;
    };
    CHECK(enabled(false));
    REQUIRE(window.rowCount == 5);
    CHECK(window.rows[3]->LabelText() == "Duplicate" && window.rows[4]->LabelText() == "Delete");

    const OutlinerEditTarget target = MakeOutlinerLevelTarget(env.allocator, *scene.levels);
    const CommandResult placed =
        OutlinerActions::PlaceActor(target, scene.levels->Document()->Revision(),
                                    ObjectTypeIdOf<Actor>(), "Actor", Vec3d(), false);
    REQUIRE(placed.IsSuccess());
    CHECK(enabled(true));
    tryout.inProgress = true;
    CHECK(enabled(false));
    tryout.inProgress = false;
    // 모드에 먼저 묻는다.
    REQUIRE(modes.Activate("A"));
    script.editState = EditorModeEditState::Halt;
    CHECK(enabled(false));
    REQUIRE(modes.Activate(SelectionModeId));
    CHECK(enabled(true));

    World* world = scene.levels->GetWorld();
    SelectionSet& selection = scene.levels->Document()->Selection();
    REQUIRE(window.rowCount == 5);
    MenuWindow::Press(*window.rows[3]);
    REQUIRE(selection.Elements().Size() == 1);
    const ObjectHandle copy = selection.Elements()[0];
    CHECK(copy != placed.created && world->HasActor(copy));
    CHECK(world->HasActor(placed.created) && !world->IsPendingDestroy(placed.created));
    CHECK(window.list->Count() == 0);

    REQUIRE(window.Fill(menus, &context));
    REQUIRE(window.rowCount == 5);
    MenuWindow::Press(*window.rows[4]);
    CHECK(selection.Elements().IsEmpty());
    CHECK(world->HasActor(placed.created) && !world->IsPendingDestroy(placed.created));

    window.panel.Reset();
    owner.Value().Reset();
    menu.Stop();
    token.Value().Reset();
    REQUIRE(scene.levels->Close(true));
}

// 거부된 것이 있거나 실패하면 알림 하나다. 모두 복제했으면 알리지 않는다.
TEST(LevelDuplication_Notices) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ViewportPanelScene scene(env);
    REQUIRE(scene.Start(env));
    MenuWindow window(env.allocator);
    REQUIRE(window.ready);
    REQUIRE(scene.levels->Open(FixedId(ViewportPanelLevelId)));
    World& world = *scene.levels->GetWorld();
    const ObjectHandle settings = world.WorldSettingsActor();
    const ActorDuplicateRefused refused[] = {{settings, ActorDuplicateRefusal::Transient},
                                             {settings, ActorDuplicateRefusal::ClassRefuses}};
    const Span<const ActorDuplicateRefused> all(refused);
    const auto last = [&window]() noexcept {
        return window.list->Item(window.list->Count() - 1)->TextElement()->GetText();
    };

    CommandResult result;
    result.status = CommandStatus::Success;
    NotifyDuplication(&window.notifications, env.allocator, world, result, {});
    CHECK(window.list->Count() == 0);
    NotifyDuplication(&window.notifications, env.allocator, world, result, all);
    REQUIRE(window.list->Count() == 1);
    CHECK(last() == "2 actors were not duplicated");

    // 남은 것이 없는 거부는 까닭만 말한다.
    result.status = CommandStatus::Rejected;
    result.issue = CommandIssue::NoTargets;
    NotifyDuplication(&window.notifications, env.allocator, world, result, all);
    REQUIRE(window.list->Count() == 2);
    CHECK(last() == "2 actors were not duplicated");

    // 하나면 이름과 까닭을 말한다.
    result.status = CommandStatus::Success;
    result.issue = CommandIssue::None;
    const Span<const ActorDuplicateRefused> single(refused, 1);
    NotifyDuplication(&window.notifications, env.allocator, world, result, single);
    REQUIRE(window.list->Count() == 3);
    CHECK(last().Contains("is not saved with the level and cannot be duplicated."));

    result.status = CommandStatus::Failed;
    result.error = ErrorCode::InvalidArgument;
    NotifyDuplication(&window.notifications, env.allocator, world, result, all);
    REQUIRE(window.list->Count() == 4);
    CHECK(last() == "The selection could not be duplicated.");
    // 알림 서비스가 없어도 된다.
    NotifyDuplication(nullptr, env.allocator, world, result, all);
    REQUIRE(scene.levels->Close(true));
}

} // namespace level_edit_menu_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
