#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Sockets/SocketDetailsLayout.h"
#include "../Private/Sockets/SocketList.h"
#include "../Private/Sockets/SocketListRow.h"
#include "../Private/Sockets/SocketManagerPanel.h"
#include "../Private/Sockets/SocketManagerTab.h"
#include "GenericCommandsTestSupport.h"
#include "MeshSocketTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Optional.h>
#include <EditorFramework/Shell/AssetDetailsExtension.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <ToolElements/Controls/ActionButton.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Controls/RotatorInputBox.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Controls/VectorInputBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/Switcher.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Popups/MenuAnchor.h>

// Socket Manager 탭의 화면 시험이다(Docs/Design/MeshEditor 16.5절 2·3·6): 행과 아이콘, 여러 개
// 고르기, 칸 안 이름 바꾸기, 만들고 바로 이름 바꾸기, 거르기와 비우기, 키, 문맥 메뉴, 고른 소켓의
// Details, 탭 내용의 수명.
namespace socket_manager_panel_tests_file {

using namespace rocks;
using namespace mesh_socket_test;
using editor::SocketDetailsLayout;
using editor::SocketList;
using editor::SocketListRow;
using editor::SocketManagerPanel;
using editor::SocketManagerTab;
using mesh_editor_window_test::GenericCommands;

namespace {

constexpr Vec2 PanelView{500, 900};
constexpr uint32 Muzzle = 0;
constexpr uint32 Grip = 1;
constexpr uint32 Sight = 2;

bool Collapsed(const ui::Element& element) noexcept {
    return element.GetVisibility() == ui::Visibility::Collapsed;
}

// 소켓 셋이 있는 Box의 패널을 창에 붙인 자리다. 명령은 소켓 편집만 부른다.
struct PanelBench {
    PanelBench() noexcept : generic(sockets.scene.allocator), app(sockets.scene.allocator) {
        Scene& scene = sockets.scene;
        app.SetClock(clock.Function());
        auto madePanel = SharedPtr<SocketManagerPanel>::TryMake(scene.allocator, scene.allocator);
        auto details = SharedPtr<ui::Overlay>::TryMake(scene.allocator, scene.allocator);
        // 메뉴 층은 Overlay 뿌리에 붙는다(제품의 창과 같다).
        auto madeRoot = SharedPtr<ui::Overlay>::TryMake(scene.allocator, scene.allocator);
        auto madeCommands = SharedPtr<ui::CommandList>::TryMake(
            scene.allocator, scene.allocator, generic.set, generic.commands.Bindings());
        ready = sockets.ready && generic.ready && madePanel && details && madeRoot && madeCommands;
        if (!ready) {
            return;
        }

        commands = madeCommands.Value();
        panel = madePanel.Value();
        ready =
            MapCommands() &&
            panel
                ->Initialize(
                    {.editing = sockets.editing,
                     .shaper = scene.shaper,
                     .platform = {.readClipboardText = &ReadTestClipboard,
                                  .writeClipboardText = &WriteTestClipboard},
                     .commands = commands,
                     .details = details.Value(),
                     .onSynced = Delegate<void()>::CreateLambda([this]() noexcept { ++synced; })})
                .IsOk() &&
            madeRoot.Value()->TryAddChild(panel).IsOk();
        if (ready) {
            app.SetRoot(madeRoot.Value());
            Frames();
        }
    }

    ~PanelBench() noexcept {
        if (panel) {
            panel->Disconnect();
        }

        app.SetRoot({});
        app.Shutdown();
    }

    bool MapCommands() noexcept {
        const auto selected = [this]() noexcept {
            return !sockets.editing->State().Selected().IsEmpty() && sockets.editing->CanEdit();
        };
        return commands
                   ->Map(editor::GenericDeleteCommand,
                         {.execute = Delegate<void()>::CreateLambda(
                              [this]() noexcept { CHECK(sockets.editing->DeleteSelected()); }),
                          .canExecute = Delegate<bool()>::CreateLambda(selected)})
                   .IsOk() &&
               commands
                   ->Map(editor::GenericDuplicateCommand,
                         {.execute = Delegate<void()>::CreateLambda(
                              [this]() noexcept { CHECK(sockets.editing->DuplicateSelected()); }),
                          .canExecute = Delegate<bool()>::CreateLambda(selected)})
                   .IsOk() &&
               commands
                   ->Map(editor::GenericRenameCommand,
                         {.execute = Delegate<void()>::CreateLambda([this]() noexcept {
                              List().BeginRename(sockets.editing->State().Selected()[0],
                                                 List().InputUser());
                          }),
                          .canExecute = Delegate<bool()>::CreateLambda(
                              [this]() noexcept { return List().CanRename(); })})
                   .IsOk();
    }

    void Frame() noexcept {
        clock.Advance(0.016);
        app.BeginFrame();
        CHECK(app.PrepareLayout(ui::Geometry::Root(PanelView, {}), SectionTestDpi));
    }

    // 새 행이 배치되고 미룬 이름 바꾸기가 열릴 때까지다.
    void Frames() noexcept {
        for (uint32 frame = 0; frame < 4; ++frame) {
            Frame();
        }
    }

    void Click(const ui::Element& element,
               input::MouseButton button = input::MouseButton::Left) noexcept {
        const ui::Geometry& geometry = element.GetGeometry();
        const Vec2 at = geometry.render.Apply(geometry.size * 0.5f);
        for (const auto type : {ui::PointerEventType::Down, ui::PointerEventType::Up}) {
            CHECK(app.RoutePointer({.type = type, .position = at, .button = button}));
        }

        Frames();
    }

    // held를 누른 채 행을 누른다.
    void ClickHeld(uint32 socket, input::Key held) noexcept {
        CHECK(app.RouteKey(SectionTestUser, input::InputEvent::KeyDown(held)));
        Click(*List().FindRow(socket));
        CHECK(app.RouteKey(SectionTestUser, input::InputEvent::KeyUp(held)));
    }

    void Key(input::Key key, input::Key held = input::Key::None) noexcept {
        if (held != input::Key::None) {
            CHECK(app.RouteKey(SectionTestUser, input::InputEvent::KeyDown(held)));
        }

        CHECK(app.RouteKey(SectionTestUser, input::InputEvent::KeyDown(key)));
        CHECK(app.RouteKey(SectionTestUser, input::InputEvent::KeyUp(key)));
        if (held != input::Key::None) {
            CHECK(app.RouteKey(SectionTestUser, input::InputEvent::KeyUp(held)));
        }

        Frames();
    }

    void Type(StringView text) noexcept {
        for (const char letter : text) {
            CHECK(app.RouteKey(SectionTestUser,
                               input::InputEvent::Text(static_cast<uint32>(letter))));
        }
    }

    // 검색 칸에 text를 치고 늦춘 알림이 올 때까지 기다린다.
    void Search(StringView text) noexcept {
        CHECK(app.SetFocus(SectionTestUser, *panel->Search()));
        panel->Search()->Box()->Editor().SelectAllText();
        if (text.IsEmpty()) {
            Key(input::Key::Backspace);
        } else {
            Type(text);
        }

        clock.Advance(ui::SearchBoxChangeDelaySeconds * 2.0);
        Frames();
        CHECK(!panel->Search()->HasPendingChange());
    }

    SocketList& List() noexcept {
        return *panel->List();
    }

    // 행이 name을 보이고 고치는 중이 아닌지다.
    bool Shows(uint32 socket, StringView name) noexcept {
        const SocketListRow* row = List().FindRow(socket);
        return row != nullptr && !row->Editor()->IsInEditMode() && row->Editor()->GetText() == name;
    }

    bool Editing(uint32 socket) noexcept {
        const SocketListRow* row = List().FindRow(socket);
        return row != nullptr && row->Editor()->IsInEditMode();
    }

    bool Shown(Span<const uint32> expected) noexcept {
        return editor::SameSockets(List().Shown(), expected);
    }

    // 목록이 고른 것이 상태와 같은지다.
    bool ListFollows() noexcept {
        const Span<const uint32> selected = sockets.editing->State().Selected();
        const ui::ListView& list = *List().List();
        bool same = list.SelectedKeys().Size() == selected.Size();
        for (const uint32 socket : selected) {
            same = same && list.IsSelected(static_cast<uint64>(socket) + 1);
        }

        return same;
    }

    // 행의 문맥 메뉴를 오른쪽 누르기로 열고 text 줄을 준다.
    ui::MenuRow* MenuEntry(uint32 socket, StringView text) noexcept {
        const SocketListRow* row = List().FindRow(socket);
        if (row == nullptr) {
            return nullptr;
        }

        Click(*row, input::MouseButton::Right);
        const ui::MenuAnchor& menu = *List().ContextMenu();
        return menu.IsOpen() ? FindPart<ui::MenuRow>(menu.MenuContent(),
                                                     [text](const ui::MenuRow& entry) noexcept {
                                                         return entry.LabelText() == text;
                                                     })
                             : nullptr;
    }

    bool Invoke(uint32 socket, StringView text) noexcept {
        ui::MenuRow* entry = MenuEntry(socket, text);
        const bool enabled = entry != nullptr && entry->IsEnabled();
        if (enabled) {
            entry->Invoke();
        }

        List().ContextMenu()->Close();
        Frames();
        return enabled;
    }

    SocketBench sockets;
    GenericCommands generic;
    ui::ManualClock clock;
    ui::Application app;
    SharedPtr<ui::CommandList> commands;
    SharedPtr<SocketManagerPanel> panel;
    uint32 synced = 0;
    bool ready = false;
};

// 탭이 짓는 것과 같은 소켓 Details 보기다.
struct DetailsBench {
    DetailsBench() noexcept : editors(sockets.scene.allocator) {
        Scene& scene = sockets.scene;
        if (!sockets.ready || !editor::RegisterDefaultValueEditors(editors)) {
            return;
        }

        auto madeLayout = SharedPtr<SocketDetailsLayout>::TryMake(scene.allocator, scene.allocator,
                                                                  sockets.editing);
        auto madeView = SharedPtr<InspectorView>::TryMake(scene.allocator, scene.allocator,
                                                          scene.shaper, ui::Platform{});
        if (!madeLayout || !madeView) {
            return;
        }

        layout = madeLayout.Value();
        view = madeView.Value();
        const bool heard = sockets.editing->State()
                               .OnChanged()
                               .TryAddRaw(layout.Get(), &SocketDetailsLayout::Sync)
                               .IsOk();
        instances[0] = {.type = ObjectTypeIdOf<StaticMesh>(),
                        .customize = Delegate<Result<void>(InspectorLayoutBuilder&)>::CreateRaw(
                            layout.Get(), &SocketDetailsLayout::Customize)};
        targets[0] = scene.box;
        view->SetAssetContext({.assets = &scene.assets.session});
        ready = heard &&
                view->Initialize({.editors = &editors, .instanceLayouts = instances}).IsOk() &&
                view->SetTargets(
                        {.document = scene.boxDoc, .commands = &scene.commands, .objects = targets})
                    .IsOk();
    }

    ~DetailsBench() noexcept {
        sockets.editing->State().OnChanged().Clear();
        view.Reset();
    }

    ui::PropertyGridSource& Source() noexcept {
        return view->Grid()->Source();
    }

    void Select(Span<const uint32> next) noexcept {
        CHECK(sockets.Select(next));
        view->FlushPending();
    }

    // 고른 소켓 여럿의 field 행이다.
    bool Describe(StringView field, ui::PropertyGridItem& item) noexcept {
        for (uint32 root = 0; root < Source().RootCount(); ++root) {
            const uint64 category = Source().RootKey(root);
            for (uint32 index = 0; index < Source().ChildCount(category); ++index) {
                if (Source().Describe(Source().ChildKey(category, index), item) &&
                    EndsWith(item.persistId, field)) {
                    return true;
                }
            }
        }

        return false;
    }

    // field 행의 값 칸을 만들어 쥔다.
    bool Make(StringView field) noexcept {
        ui::PropertyGridItem item;
        if (!Describe(field, item)) {
            return false;
        }

        auto made = Source().MakeValueElement(item, sockets.scene.allocator);
        return made && values.TryPushBack(Move(made.Value())).IsOk();
    }

    SocketBench sockets;
    InspectorValueEditors editors;
    SharedPtr<SocketDetailsLayout> layout;
    InspectorInstanceLayout instances[1];
    ObjectHandle targets[1];
    SharedPtr<InspectorView> view;
    Array<SharedPtr<ui::Element>> values{sockets.scene.allocator};
    bool ready = false;
};

} // namespace

// 행마다 이름이 있고 임포트한 소켓에만 아이콘이 있다. 수는 거르지 않은 수다. 고른 소켓이 없으면
// 안내 글이다.
TEST(SocketManagerPanel_Rows) {
    PanelBench bench;
    REQUIRE(bench.ready);
    CHECK(bench.Shows(Muzzle, "Muzzle") && bench.Shows(Grip, "Grip") &&
          bench.Shows(Sight, "Sight"));
    const ui::Frame* icon = bench.List().FindRow(Muzzle)->ImportedIcon();
    CHECK(!Collapsed(*icon) && TipShows(bench.List().FindRow(Muzzle)->ImportedIcon(),
                                        "Socket was imported from the source mesh."));
    CHECK(Collapsed(*bench.List().FindRow(Grip)->ImportedIcon()));
    CHECK(ShowsAs(bench.panel->CountLabel()->BoundText(), "3 sockets"));
    CHECK(FindText(bench.panel->DetailsSwitcher()->ActiveChild(), "Select a Socket") != nullptr);

    bench.Click(*bench.List().FindRow(Grip));
    const uint32 grip[] = {Grip};
    CHECK(bench.sockets.Selected(grip) && bench.ListFollows());
    CHECK(FindText(bench.panel->DetailsSwitcher()->ActiveChild(), "Select a Socket") == nullptr);
    CHECK(bench.sockets.Unchanged() && bench.synced != 0u);

    // 밖에서 바꾼 이름과 수를 따라간다.
    REQUIRE(bench.sockets.editing->Rename(Sight, "Scope"));
    bench.Frames();
    CHECK(bench.Shows(Sight, "Scope") && bench.sockets.Selected(grip));
    REQUIRE(bench.sockets.Undo());
    REQUIRE(PutSockets(bench.sockets.scene));
    REQUIRE(bench.sockets.editing->DeleteSelected());
    bench.Frames();
    CHECK(bench.Shows(1, "Sight") && bench.List().FindRow(2) == nullptr);
    CHECK(ShowsAs(bench.panel->CountLabel()->BoundText(), "2 sockets"));
}

// Ctrl은 더하고 빼고 Shift는 범위다. 상태에서 고른 것도 목록이 보인다.
TEST(SocketManagerPanel_MultiSelect) {
    PanelBench bench;
    REQUIRE(bench.ready);
    bench.Click(*bench.List().FindRow(Muzzle));
    bench.ClickHeld(Sight, input::Key::LeftControl);
    CHECK(bench.sockets.editing->State().Selected().Size() == 2u &&
          !bench.sockets.editing->State().IsSelected(Grip) && bench.ListFollows());
    bench.ClickHeld(Muzzle, input::Key::LeftControl);
    const uint32 sight[] = {Sight};
    CHECK(bench.sockets.Selected(sight));

    bench.Click(*bench.List().FindRow(Muzzle));
    bench.ClickHeld(Sight, input::Key::LeftShift);
    CHECK(bench.sockets.editing->State().Selected().Size() == 3u && bench.ListFollows());

    // 다른 행의 이름을 고치다 누르면 그 이름이 확정되고, 누른 행이 Shift 범위의 기준이다.
    bench.Click(*bench.List().FindRow(Sight));
    bench.List().BeginRename(Sight, SectionTestUser);
    bench.Frames();
    REQUIRE(bench.Editing(Sight));
    bench.List().FindRow(Sight)->Editor()->Box()->Editor().SelectAllText();
    bench.Type("Scope");
    bench.Click(*bench.List().FindRow(Muzzle));
    CHECK(bench.Shows(Sight, "Scope") && bench.ListFollows());
    bench.ClickHeld(Grip, input::Key::LeftShift);
    const uint32 head[] = {Muzzle, Grip};
    CHECK(bench.sockets.Selected(head) && bench.ListFollows());

    const uint32 pair[] = {Sight, Grip};
    REQUIRE(bench.sockets.Select(pair));
    bench.Frames();
    CHECK(bench.ListFollows() && bench.sockets.Selected(pair));
}

// F2로 칸을 열고 Enter로 확정한다. 쓸 수 없는 이름은 오류를 보이고 확정되지 않는다. Esc는
// 되돌린다. 여럿을 골랐거나 읽기 전용이면 열리지 않는다.
TEST(SocketManagerPanel_RenameInPlace) {
    PanelBench bench;
    REQUIRE(bench.ready);
    bench.Click(*bench.List().FindRow(Grip));
    bench.Key(input::Key::F2);
    REQUIRE(bench.Editing(Grip));
    ui::EditableTextBox& box = *bench.List().FindRow(Grip)->Editor()->Box();
    box.Editor().SelectAllText();
    bench.Type("Muzzle");
    CHECK(box.HasError() && ShowsAs(box.ErrorText(), "Socket name in use!"));
    bench.Key(input::Key::Enter);
    CHECK(bench.Editing(Grip) && bench.sockets.Unchanged());

    // 고치는 동안의 Delete는 글을 지운다.
    box.Editor().SelectAllText();
    bench.Key(input::Key::Delete);
    CHECK(box.HasError() && ShowsAs(box.ErrorText(), "Sockets must have a name!"));
    bench.Type("Handle");
    CHECK(!box.HasError());
    bench.Key(input::Key::Enter);
    CHECK(bench.Shows(Grip, "Handle") && bench.sockets.Recorded("Set Socket Name"));

    bench.Key(input::Key::F2);
    REQUIRE(bench.Editing(Grip));
    bench.Type("Gone");
    bench.Key(input::Key::Escape);
    CHECK(bench.Shows(Grip, "Handle") && bench.sockets.Unchanged());

    const uint32 pair[] = {Muzzle, Grip};
    REQUIRE(bench.sockets.Select(pair));
    CHECK(!bench.List().CanRename());
    bench.sockets.scene.boxDoc->SetReadOnly(true);
    bench.List().BeginRename(Grip, SectionTestUser);
    bench.Frames();
    CHECK(!bench.Editing(Grip));
    bench.sockets.scene.boxDoc->SetReadOnly(false);
}

// 이름을 고치는 동안 소켓 수나 고치던 번호의 소켓이 바뀌면 고치던 이름은 버린다(다른 소켓에 쓰이지
// 않는다). 다른 소켓의 이름만 바뀌면 남는다.
TEST(SocketManagerPanel_EditingDuringOutsideChanges) {
    PanelBench bench;
    REQUIRE(bench.ready);
    bench.List().BeginRename(Sight, SectionTestUser);
    bench.Frames();
    REQUIRE(bench.Editing(Sight));
    bench.Type("Scope");
    REQUIRE(bench.sockets.editing->Rename(Muzzle, "Barrel"));
    bench.Frames();
    CHECK(bench.Editing(Sight) && bench.Shows(Muzzle, "Barrel"));

    // 수가 같아도 고치던 번호의 소켓이 바뀌면 버린다.
    REQUIRE(bench.sockets.scene.EditBox(SocketFieldsOfMesh, [](StaticMesh& mesh) noexcept {
        const Name grip = mesh.sockets[Grip].name;
        mesh.sockets[Grip].name = mesh.sockets[Sight].name;
        mesh.sockets[Sight].name = grip;
    }));
    bench.Frames();
    CHECK(!bench.Editing(Sight) && bench.Shows(Sight, "Grip") && bench.Shows(Grip, "Sight"));
    REQUIRE(bench.sockets.Undo());
    bench.Frames();
    bench.List().BeginRename(Sight, SectionTestUser);
    bench.Frames();
    REQUIRE(bench.Editing(Sight));
    bench.Type("Scope");

    const uint32 muzzle[] = {Muzzle};
    REQUIRE(bench.sockets.Select(muzzle));
    REQUIRE(bench.sockets.editing->DeleteSelected());
    bench.Frames();
    const StringView names[] = {"Grip", "Sight"};
    CHECK(bench.sockets.Names(names));
    CHECK(bench.Shows(0, "Grip") && bench.Shows(1, "Sight"));
}

// Create Socket 단추는 만들고 이름 칸을 연다. 첫 확정은 이름 바꾸기 하나다. 읽기 전용이면 단추가
// 없다.
TEST(SocketManagerPanel_CreateRenames) {
    PanelBench bench;
    REQUIRE(bench.ready);
    CHECK(TipShows(bench.panel->CreateButton(), "Create Socket"));
    bench.Click(*bench.panel->CreateButton());
    CHECK(bench.sockets.Recorded("Create Socket"));
    const uint32 created[] = {3};
    CHECK(bench.sockets.Selected(created) && bench.ListFollows());
    REQUIRE(bench.Editing(3));
    bench.List().FindRow(3)->Editor()->Box()->Editor().SelectAllText();
    bench.Type("Stock");
    bench.Key(input::Key::Enter);
    CHECK(bench.Shows(3, "Stock") && bench.sockets.Recorded("Set Socket Name"));
    CHECK(ShowsAs(bench.panel->CountLabel()->BoundText(), "4 sockets"));

    bench.sockets.scene.boxDoc->SetReadOnly(true);
    bench.Frames();
    CHECK(Collapsed(*bench.panel->CreateButton()));
    bench.sockets.scene.boxDoc->SetReadOnly(false);
    bench.Frames();
    CHECK(!Collapsed(*bench.panel->CreateButton()));
}

// 거르기는 이름에 든 글이다(대소문자 무시). 보이지 않게 된 소켓은 고른 것에서 빠진다. 새로 만들거나
// 이름을 바꾼 소켓이 걸러지면 거르기를 비운다.
TEST(SocketManagerPanel_Filter) {
    PanelBench bench;
    REQUIRE(bench.ready);
    const uint32 all[] = {Muzzle, Grip, Sight};
    const uint32 withI[] = {Grip, Sight};
    REQUIRE(bench.sockets.Select(all));
    bench.Search("I");
    CHECK(bench.Shown(withI) && bench.sockets.Selected(withI) && bench.ListFollows());
    CHECK(bench.List().FindRow(Muzzle) == nullptr && bench.Shows(Sight, "Sight"));
    CHECK(ShowsAs(bench.panel->CountLabel()->BoundText(), "3 sockets"));

    // 걸러진 목록의 첫 행은 소켓 1이다.
    bench.Click(*bench.List().FindRow(Grip));
    const uint32 grip[] = {Grip};
    CHECK(bench.sockets.Selected(grip));
    REQUIRE(bench.sockets.editing->Rename(Grip, "Holder"));
    bench.Frames();
    CHECK(bench.Shown(all) && bench.List().Filter().IsEmpty() &&
          bench.panel->Search()->GetText().IsEmpty());
    CHECK(bench.sockets.Selected(grip));

    bench.Search("muzz");
    const uint32 muzzle[] = {Muzzle};
    CHECK(bench.Shown(muzzle) && bench.sockets.Selected({}));
    bench.Click(*bench.panel->CreateButton());
    CHECK(bench.List().Filter().IsEmpty() && bench.List().Shown().Size() == 4u);
    CHECK(bench.Editing(3));
    bench.Key(input::Key::Escape);

    // 걸러 둔 채 복제하면 이름에 같은 글이 있어 거르기가 남는다.
    bench.Search("muzz");
    REQUIRE(bench.sockets.Select(muzzle));
    REQUIRE(bench.sockets.editing->DuplicateSelected());
    bench.Frames();
    const uint32 both[] = {Muzzle, 4};
    CHECK(bench.Shown(both) && bench.List().Filter() == "muzz");
    bench.Search("");
    CHECK(bench.List().Shown().Size() == 5u);
}

// 목록에 초점이 있을 때의 키와, 고른 행·고르지 않은 행의 문맥 메뉴다.
TEST(SocketManagerPanel_KeysAndMenu) {
    PanelBench bench;
    REQUIRE(bench.ready);
    bench.Click(*bench.List().FindRow(Muzzle));
    bench.Key(input::Key::D, input::Key::LeftControl);
    CHECK(bench.sockets.Recorded("Duplicate Socket") && bench.Shows(3, "Muzzle_0"));
    bench.Key(input::Key::Delete);
    CHECK(bench.sockets.Recorded("Delete Sockets") && bench.List().FindRow(3) == nullptr);

    // 고르지 않은 행이면 그것만 고른다.
    const uint32 pair[] = {Muzzle, Grip};
    REQUIRE(bench.sockets.Select(pair));
    bench.Frames();
    const ui::MenuRow* rename = bench.MenuEntry(Sight, "Rename");
    REQUIRE(rename != nullptr);
    CHECK(rename->IsEnabled());
    const uint32 sight[] = {Sight};
    CHECK(bench.sockets.Selected(sight));
    bench.List().ContextMenu()->Close();
    bench.Frames();

    // 고른 행이면 여럿을 그대로 둔다.
    REQUIRE(bench.sockets.Select(pair));
    bench.Frames();
    rename = bench.MenuEntry(Grip, "Rename");
    REQUIRE(rename != nullptr);
    CHECK(!rename->IsEnabled() && bench.sockets.Selected(pair));
    bench.List().ContextMenu()->Close();
    bench.Frames();
    CHECK(bench.Invoke(Grip, "Delete"));
    const StringView left[] = {"Sight"};
    CHECK(bench.sockets.Recorded("Delete Sockets") && bench.sockets.Names(left));

    REQUIRE(bench.Invoke(0, "Rename"));
    CHECK(bench.Editing(0));
    bench.Key(input::Key::Escape);
    CHECK(bench.Invoke(0, "Duplicate") && bench.sockets.Recorded("Duplicate Socket"));

    // 고른 것이 없는 빈 자리에서는 열리지 않는다.
    bench.sockets.editing->State().Clear();
    bench.Click(bench.List(), input::MouseButton::Right);
    CHECK(!bench.List().ContextMenu()->IsOpen());
}

// 하나면 그 소켓의 필드 행이고, 다른 소켓을 고르면 따라간다. 없으면 행이 없다.
TEST(SocketDetailsLayout_One) {
    DetailsBench bench;
    REQUIRE(bench.ready);
    CHECK(bench.Source().RootCount() == 0u);
    const uint32 grip[] = {Grip};
    bench.Select(grip);
    REQUIRE(bench.Source().RootCount() == 1u);
    ui::PropertyGridItem item;
    REQUIRE(bench.Source().Describe(bench.Source().RootKey(0), item));
    CHECK(item.displayName.text.SourcePattern() == "Static Mesh Socket");
    CHECK(bench.layout->VectorBox(SocketField::Location).Get() == nullptr);

    FieldValue tag(bench.sockets.scene.allocator);
    tag.kind = ValueKind::Utf8String;
    REQUIRE(tag.string.TryAssign("grip"));
    auto written = bench.view->FindField("StaticMesh/Static Mesh Socket/tag").Set(tag);
    CHECK(written && written.Value().IsSuccess());
    CHECK(bench.sockets.Socket(
        Grip, [](const MeshSocket& socket) noexcept { return socket.tag.View() == "grip"; }));

    const uint32 sight[] = {Sight};
    bench.Select(sight);
    REQUIRE(tag.string.TryAssign("sight"));
    written = bench.view->FindField("StaticMesh/Static Mesh Socket/tag").Set(tag);
    CHECK(written && written.Value().IsSuccess());
    CHECK(bench.sockets.Socket(
        Sight, [](const MeshSocket& socket) noexcept { return socket.tag.View() == "sight"; }));
    CHECK(bench.sockets.Socket(
        Grip, [](const MeshSocket& socket) noexcept { return socket.tag.View() == "grip"; }));
    REQUIRE(bench.sockets.editing->DeleteSelected());
    bench.view->FlushPending();
    CHECK(bench.Source().RootCount() == 0u);
}

// 여럿이면 같은 값은 그 값, 다른 값은 "Multiple Values"다. 성분 하나를 정하면 고른 소켓 모두의 그
// 성분이 바뀌고, 밖에서 바뀐 값도 따라간다.
TEST(SocketDetailsLayout_Many) {
    DetailsBench bench;
    REQUIRE(bench.ready);
    const uint32 pair[] = {Muzzle, Sight};
    bench.Select(pair);
    REQUIRE(bench.Make("relativeLocation") && bench.Make("relativeRotation") &&
            bench.Make("relativeScale") && bench.Make("tag"));
    const auto location = bench.layout->VectorBox(SocketField::Location);
    const auto rotation = bench.layout->RotationBox();
    const auto scale = bench.layout->VectorBox(SocketField::Scale);
    const auto tag = bench.layout->TagBox();
    REQUIRE(location && rotation && scale && tag);
    CHECK(!location->Component(0).HasValue() && !location->Component(1).HasValue() &&
          location->Component(2) == Optional<double>(0.0));
    CHECK(scale->IsDetermined() && rotation->GetRotator().HasValue());
    CHECK(tag->Editor().GetText().IsEmpty() &&
          ShowsAs(tag->Editor().HintText(), "Multiple Values"));

    bench.sockets.records = bench.sockets.UndoCount();
    REQUIRE(TypeNumber(*location->Entry(0), "42"));
    CHECK(bench.sockets.Recorded("Edit relativeLocation"));
    CHECK(location->Component(0) == Optional<double>(42.0));
    CHECK(bench.sockets.Socket(Sight, [](const MeshSocket& socket) noexcept {
        return socket.relativeLocation == Vec3d(42.0, 5.0, 0.0);
    }));
    CHECK(bench.sockets.Socket(
        Grip, [](const MeshSocket& socket) noexcept { return socket.relativeLocation.x == 20.0; }));

    // 초점만 지나간 칸은 줄여 보인 수로 값을 바꾸지 않는다.
    constexpr double Third = 100.0 / 3.0;
    REQUIRE(bench.sockets.scene.EditBox(SocketFieldsOfMesh, [](StaticMesh& mesh) noexcept {
        mesh.sockets[Muzzle].relativeLocation.z = Third;
        mesh.sockets[Sight].relativeLocation.z = Third;
    }));
    REQUIRE(location->Component(2) == Optional<double>(Third));
    bench.sockets.records = bench.sockets.UndoCount();
    ui::EditableText& third = location->Entry(2)->TextBox()->Editor();
    third.OnFocusReceived(SectionTestUser);
    third.OnFocusLost(SectionTestUser);
    CHECK(bench.sockets.Unchanged() && location->Component(2) == Optional<double>(Third));

    // 회전 칸의 차례는 Roll·Pitch·Yaw다.
    REQUIRE(TypeNumber(*rotation->Vector()->Entry(ui::RotatorYawComponent), "30"));
    CHECK(bench.sockets.Socket(Muzzle, [](const MeshSocket& socket) noexcept {
        return socket.relativeRotation.yaw == 30.0 && socket.relativeRotation.roll == 0.0;
    }));

    // 손대지 않은 태그 칸의 확정은 섞인 태그를 지우지 않는다.
    bench.sockets.records = bench.sockets.UndoCount();
    tag->Editor().OnFocusReceived(SectionTestUser);
    tag->Editor().OnFocusLost(SectionTestUser);
    CHECK(bench.sockets.Unchanged());
    tag->Editor().OnFocusReceived(SectionTestUser);
    REQUIRE(tag->Editor().SetText("shared"));
    tag->Editor().OnFocusLost(SectionTestUser);
    CHECK(bench.sockets.Recorded("Edit tag") && tag->Editor().HintText().IsEmpty());

    // 밖에서 한 소켓만 바뀌면 그 성분이 갈린다.
    REQUIRE(bench.sockets.scene.EditBox(SocketFieldsOfMesh, [](StaticMesh& mesh) noexcept {
        mesh.sockets[Muzzle].relativeScale.y = 3.0;
        CHECK(mesh.sockets[Sight].tag.TryAssign("other"));
    }));
    CHECK(scale->Component(0) == Optional<double>(1.0) && !scale->Component(1).HasValue());
    CHECK(tag->Editor().GetText().IsEmpty());
}

// 여럿의 행에도 되돌리기 화살표가 있고, 읽기 전용이면 칸이 꺼진다.
TEST(SocketDetailsLayout_ManyResets) {
    DetailsBench bench;
    REQUIRE(bench.ready);
    const uint32 pair[] = {Muzzle, Sight};
    bench.Select(pair);
    ui::PropertyGridItem location;
    ui::PropertyGridItem scale;
    REQUIRE(bench.Describe("relativeLocation", location) && bench.Describe("relativeScale", scale));
    CHECK(location.customResetVisible && !scale.customResetVisible);
    bench.Source().OnResetToDefault(location.key);
    CHECK(bench.sockets.Socket(Sight, [](const MeshSocket& socket) noexcept {
        return socket.relativeLocation == Vec3d();
    }));
    REQUIRE(bench.Describe("relativeLocation", location));
    CHECK(!location.customResetVisible && location.enabled);
    bench.sockets.scene.boxDoc->SetReadOnly(true);
    REQUIRE(bench.Describe("relativeLocation", location));
    CHECK(!location.enabled);
    bench.sockets.scene.boxDoc->SetReadOnly(false);
}

// 탭 내용은 처음 부를 때 한 번 만들고, 세부 공장이 실패하면 다음에 다시 만든다. 놓은 뒤에는
// NotReady다.
TEST(SocketManagerTab_ContentLifetime) {
    SocketBench sockets;
    REQUIRE(sockets.ready);
    Scene& scene = sockets.scene;
    uint32 made = 0;
    uint32 released = 0;
    bool fail = true;
    editor::ShellExtensions extensions(scene.allocator);
    const auto token = extensions.RegisterAssetDetails(
        {.make = editor::AssetDetailsFactory::CreateLambda(
             [&](const editor::AssetDetailsArgs& args) noexcept {
                 using DetailsResult = Result<editor::AssetDetailsContent>;
                 ++made;
                 CHECK(args.instanceLayouts.Size() == 1u);
                 auto element = SharedPtr<ui::Overlay>::TryMake(scene.allocator, scene.allocator);
                 if (!element || fail) {
                     return DetailsResult::Failure(ErrorCode::OutOfMemory);
                 }

                 editor::AssetDetailsContent content;
                 content.element = SharedPtr<ui::Element>(element.Value());
                 content.release =
                     Delegate<void()>::CreateLambda([&released]() noexcept { ++released; });
                 return DetailsResult::Success(Move(content));
             }),
         .lease = {}});
    REQUIRE(token);

    SocketManagerTab tab(scene.allocator);
    CHECK(tab.Content().Error() == ErrorCode::NotReady);
    CHECK(tab.Start({}).Error() == ErrorCode::InvalidArgument);
    SocketManagerTab::StartArgs args{.extensions = &extensions, .editing = sockets.editing};
    args.details.allocator = &scene.allocator;
    args.details.document = scene.boxDoc;
    args.details.commands = &scene.commands;
    args.details.object = scene.box;
    args.details.shaper = scene.shaper;
    REQUIRE(tab.Start(args));
    CHECK(tab.Start(args).Error() == ErrorCode::AlreadyExists);
    CHECK(tab.Panel() == nullptr && made == 0u);

    CHECK(!tab.Content() && tab.Panel() == nullptr && tab.DetailsLayout() == nullptr);
    fail = false;
    const auto content = tab.Content();
    REQUIRE(content);
    CHECK(content.Value().Get() == tab.Panel() && made == 2u);
    CHECK(tab.Panel()->List()->Shown().Size() == 3u);
    // 명령을 주지 않은 목록은 문맥 메뉴를 열지 않는다.
    const uint32 muzzle[] = {Muzzle};
    REQUIRE(sockets.Select(muzzle));
    SocketList& list = *tab.Panel()->List();
    (void)list.OnPointerEvent(
        {.type = ui::PointerEventType::Up, .position = {}, .button = input::MouseButton::Right});
    CHECK(!list.ContextMenu()->IsOpen());
    const auto again = tab.Content();
    CHECK(again && again.Value().Get() == content.Value().Get() && made == 2u);

    tab.Release();
    CHECK(released == 1u && tab.Content().Error() == ErrorCode::NotReady);
    tab.Release();
    CHECK(released == 1u);
    CHECK(sockets.editing->Create());
}

} // namespace socket_manager_panel_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
