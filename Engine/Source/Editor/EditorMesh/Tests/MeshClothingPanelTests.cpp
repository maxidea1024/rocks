#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Clothing/ClothAddMenu.h"
#include "../Private/Clothing/ClothDataList.h"
#include "../Private/Clothing/ClothDeformerSettings.h"
#include "../Private/Clothing/ClothDetailsLayout.h"
#include "../Private/Clothing/ClothListRow.h"
#include "../Private/Clothing/ClothMaskList.h"
#include "../Private/Clothing/ClothVertexColorPanel.h"
#include "../Private/Clothing/ClothingPanel.h"
#include "../Private/Clothing/ClothingState.h"
#include "../Private/Clothing/ClothingTab.h"
#include "../Private/MeshEditorWindow.h"
#include "MeshClothTestSupport.h"

#include <Base/InitializerList.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/Shell/AssetDetailsExtension.h>
#include <EditorFramework/Shell/AssetEditorExtension.h>
#include <EditorFramework/Shell/ShellAssetBrowsing.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorMesh/MeshEditorIds.h>
#include <ToolElements/Controls/ActionButton.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <ToolElements/Docking/DockManager.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Controls/ComboBox.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Layout/ExpandableArea.h>
#include <UiFramework/Layout/Switcher.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Popups/MenuAnchor.h>

// Clothing 탭의 화면 시험이다(Docs/Design/MeshEditor 12.5·12.7절 MX4c): 목록과 고르기, 칸 안 이름
// 바꾸기, 지우기 키, 문맥 메뉴, 마스크 더하기·켜기, 렌더 매핑 설정, LOD 콤보, 천 Details, 탭.
namespace mesh_clothing_panel_tests_file {

using namespace mesh_cloth_test;
using editor::ClothDataList;
using editor::ClothDeformerSettings;
using editor::ClothDetailsLayout;
using editor::ClothingPanel;
using editor::ClothingState;
using editor::ClothingTab;
using editor::ClothList;
using editor::ClothListRow;
using editor::ClothMaskList;
using editor::ClothVertexColorPanel;
using editor::MeshEditorWindow;

namespace {

constexpr Vec2 PanelView{500, 900};
constexpr uint32 Cloak = 0;
constexpr uint32 Belt = 1;
constexpr uint32 Reach = 0;
constexpr uint32 Spare = 1;
constexpr uint32 Loose = 2;
// 어느 에셋의 것도 아닌 번호다.
constexpr uint64 MissingMeshId = 7399;
constexpr StringView VertexColorLabel = "Copy From Vertex Color";

// 셸 Generic 셋(F2·Delete)이 등록된 명령이다.
struct GenericCommands {
    explicit GenericCommands(Allocator& allocator) noexcept : commands(allocator), set(allocator) {
        ready = set.Add(editor::GenericRenameCommand, Invariant("Rename"), Invariant("Rename"),
                        {.primary = {.key = input::Key::F2}, .secondary = {}})
                    .IsOk() &&
                set.Add(editor::GenericDeleteCommand, Invariant("Delete"), Invariant("Delete"),
                        {.primary = {.key = input::Key::Delete}, .secondary = {}})
                    .IsOk();
        auto registered = commands.RegisterSet(editor::GenericCommandSetName, set);
        ready = ready && registered.IsOk();
        if (registered) {
            token = Move(registered.Value());
        }
    }

    editor::EditorCommands commands;
    ui::CommandSet set;
    editor::CommandSetToken token;
    bool ready = false;
};

// 천 둘과 마스크가 있는 Body의 패널을 창에 붙인 자리다.
struct PanelBench {
    PanelBench() noexcept
        : window(scene.allocator, ""), generic(scene.allocator), browsing(scene.allocator),
          app(scene.allocator) {
        app.SetClock(clock.Function());
        auto madeState = SharedPtr<ClothingState>::TryMake(scene.allocator, scene.allocator);
        auto madePanel = SharedPtr<ClothingPanel>::TryMake(scene.allocator, scene.allocator);
        auto details = SharedPtr<ui::Overlay>::TryMake(scene.allocator, scene.allocator);
        // 메뉴 층은 Overlay 뿌리에 붙는다(제품의 창과 같다).
        auto madeRoot = SharedPtr<ui::Overlay>::TryMake(scene.allocator, scene.allocator);
        ready = scene.ready && generic.ready && madeState && madePanel && details && madeRoot &&
                AddCloths(scene, true);
        if (!ready) {
            return;
        }

        state = madeState.Value();
        panel = madePanel.Value();
        ready =
            state
                ->Start({.document = scene.bodyDoc,
                         .commands = &scene.commands,
                         .mesh = scene.body,
                         .window = &window})
                .IsOk() &&
            panel
                ->Initialize(
                    {.state = state,
                     .shaper = scene.shaper,
                     .commands = &generic.commands,
                     .details = details.Value(),
                     .onSynced = Delegate<void()>::CreateLambda([this]() noexcept { ++synced; }),
                     .assets = &scene.assets.session,
                     .browsing = &browsing})
                .IsOk() &&
            madeRoot.Value()->TryAddChild(panel).IsOk();
        if (ready) {
            app.SetRoot(madeRoot.Value());
            Frame();
        }
    }

    ~PanelBench() noexcept {
        if (panel) {
            panel->Disconnect();
        }

        app.SetRoot({});
        app.Shutdown();
        if (state) {
            state->Release();
        }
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

    void Key(input::Key key) noexcept {
        CHECK(app.RouteKey(SectionTestUser, input::InputEvent::KeyDown(key)));
        CHECK(app.RouteKey(SectionTestUser, input::InputEvent::KeyUp(key)));
        Frames();
    }

    void Type(StringView text) noexcept {
        for (const char letter : text) {
            CHECK(app.RouteKey(SectionTestUser,
                               input::InputEvent::Text(static_cast<uint32>(letter))));
        }
    }

    // 행이 name을 보이고 고치는 중이 아닌지다.
    static bool Shows(const ClothList& list, uint32 row, StringView name) noexcept {
        const ClothListRow* found = list.FindRow(row);
        return found != nullptr && !found->Editor()->IsInEditMode() &&
               found->Editor()->GetText() == name;
    }

    static bool Editing(const ClothList& list, uint32 row) noexcept {
        const ClothListRow* found = list.FindRow(row);
        return found != nullptr && found->Editor()->IsInEditMode();
    }

    // 열린 anchor 메뉴에서 글이 text인 줄이다.
    static ui::MenuRow* Entry(const ui::MenuAnchor& anchor, StringView text) noexcept {
        return FindPart<ui::MenuRow>(anchor.MenuContent(), [text](const ui::MenuRow& row) noexcept {
            return row.LabelText() == text;
        });
    }

    // 행의 문맥 메뉴를 오른쪽 누르기로 열고 text 줄을 준다.
    ui::MenuRow* MenuEntry(const ClothList& list, uint32 row, StringView text) noexcept {
        const ClothListRow* found = list.FindRow(row);
        if (found == nullptr) {
            return nullptr;
        }

        Click(*found, input::MouseButton::Right);
        return list.ContextMenu()->IsOpen() ? Entry(*list.ContextMenu(), text) : nullptr;
    }

    // 문맥 메뉴 text 항목을 실행한다.
    bool Invoke(const ClothList& list, uint32 row, StringView text) noexcept {
        ui::MenuRow* entry = MenuEntry(list, row, text);
        const bool enabled = entry != nullptr && entry->IsEnabled();
        if (enabled) {
            entry->Invoke();
        }

        list.ContextMenu()->Close();
        Frames();
        return enabled;
    }

    // 하위 메뉴 menu의 text 항목을 실행한다.
    bool InvokeSub(const ClothList& list, uint32 row, StringView menu, StringView text) noexcept {
        ui::MenuRow* parent = MenuEntry(list, row, menu);
        bool invoked = parent != nullptr && parent->IsEnabled() && parent->HasSubMenu() &&
                       parent->OpenSubMenuFocused(SectionTestUser).IsOk();
        Frame();
        ui::MenuRow* entry = invoked ? Entry(*parent, text) : nullptr;
        invoked = entry != nullptr && entry->IsEnabled();
        if (invoked) {
            entry->Invoke();
        }

        list.ContextMenu()->Close();
        Frames();
        return invoked;
    }

    // Cloak LOD 0의 모든 시뮬레이션 정점에 색을 준다.
    bool PaintColors(const Color& color) noexcept {
        bool made = true;
        const bool edited = scene.EditBody(ClothFields, [&](SkeletalMesh& mesh) noexcept {
            ClothSimMesh& sim = mesh.clothing[Cloak].lods[0].simMesh;
            sim.colors.Clear();
            for (usize vertex = 0; vertex < sim.positions.Size(); ++vertex) {
                made = made && sim.colors.TryPushBack(color).IsOk();
            }
        });
        Frames();
        return edited && made;
    }

    // Loose 마스크 메뉴의 정점 색 판을 연다. 열지 못하면 null이다.
    ClothVertexColorPanel* OpenVertexColors() noexcept {
        ui::MenuRow* entry = MenuEntry(Masks(), Loose, VertexColorLabel);
        if (entry == nullptr || !entry->IsEnabled() || !entry->Open()) {
            return nullptr;
        }

        Frame();
        return FindPart<ClothVertexColorPanel>(
            entry->MenuContent(), [](const ClothVertexColorPanel&) noexcept { return true; });
    }

    float LooseValue() noexcept {
        float value = -1.0f;
        CHECK(scene.ReadBody([&value](const SkeletalMesh& mesh) noexcept {
            value = mesh.clothing[Cloak].lods[0].weightMaps[Loose].values[0];
            return true;
        }));
        return value;
    }

    ClothDataList& Data() noexcept {
        return *panel->DataList();
    }

    ClothMaskList& Masks() noexcept {
        return *panel->MaskList();
    }

    usize UndoCount() noexcept {
        return scene.bodyDoc->History().UndoCount();
    }

    StringView UndoTitle() noexcept {
        return scene.bodyDoc->History().NextUndoTitle();
    }

    Scene scene;
    RecordingWindow window;
    GenericCommands generic;
    editor::ShellAssetBrowsing browsing;
    ui::ManualClock clock;
    ui::Application app;
    SharedPtr<ClothingState> state;
    SharedPtr<ClothingPanel> panel;
    uint32 synced = 0;
    bool ready = false;
};

bool Collapsed(const ui::Element& element) noexcept {
    return element.GetVisibility() == ui::Visibility::Collapsed;
}

// 천 하나짜리 Details 보기다(탭이 짓는 것과 같은 배치).
struct ClothDetailsBench {
    ClothDetailsBench() noexcept : editors(scene.allocator) {
        auto madeState = SharedPtr<ClothingState>::TryMake(scene.allocator, scene.allocator);
        ready = scene.ready && madeState && AddCloths(scene, false) &&
                editor::RegisterDefaultValueEditors(editors).IsOk();
        if (!ready) {
            return;
        }

        state = madeState.Value();
        auto madeLayout =
            SharedPtr<ClothDetailsLayout>::TryMake(scene.allocator, scene.allocator, state);
        auto madeView = SharedPtr<InspectorView>::TryMake(scene.allocator, scene.allocator,
                                                          scene.shaper, ui::Platform{});
        ready =
            madeLayout && madeView &&
            state
                ->Start(
                    {.document = scene.bodyDoc, .commands = &scene.commands, .mesh = scene.body})
                .IsOk();
        if (!ready) {
            return;
        }

        layout = madeLayout.Value();
        view = madeView.Value();
        state->SetOnChanged(Delegate<void()>::CreateRaw(layout.Get(), &ClothDetailsLayout::Sync));
        instances[0] = {.type = ObjectTypeIdOf<SkeletalMesh>(),
                        .customize = Delegate<Result<void>(InspectorLayoutBuilder&)>::CreateRaw(
                            layout.Get(), &ClothDetailsLayout::Customize)};
        targets[0] = scene.body;
        view->SetAssetContext({.assets = &scene.assets.session});
        ready =
            view->Initialize({.editors = &editors, .instanceLayouts = instances}).IsOk() &&
            view->SetTargets(
                    {.document = scene.bodyDoc, .commands = &scene.commands, .objects = targets})
                .IsOk();
    }

    ~ClothDetailsBench() noexcept {
        view.Reset();
        if (state) {
            state->Release();
        }
    }

    ui::PropertyGridSource& Source() noexcept {
        return view->Grid()->Source();
    }

    StringView RootName(uint32 index) noexcept {
        ui::PropertyGridItem item;
        return Source().Describe(Source().RootKey(index), item)
                   ? item.displayName.text.SourcePattern()
                   : StringView{};
    }

    Scene scene;
    InspectorValueEditors editors;
    SharedPtr<ClothingState> state;
    SharedPtr<ClothDetailsLayout> layout;
    InspectorInstanceLayout instances[1];
    ObjectHandle targets[1];
    SharedPtr<InspectorView> view;
    bool ready = false;
};

// 세부 내용 대신 빈 요소를 주고 받은 배치 수를 세는 세부 공장이다.
struct DetailsCounter {
    editor::AssetDetailsExtension Make(Allocator& allocator) noexcept {
        Allocator* memory = &allocator;
        return {.make = editor::AssetDetailsFactory::CreateLambda(
                    [this, memory](const editor::AssetDetailsArgs& args) noexcept {
                        using DetailsResult = Result<editor::AssetDetailsContent>;
                        ++made;
                        layouts = args.instanceLayouts.Size();
                        auto element = SharedPtr<ui::Overlay>::TryMake(*memory, *memory);
                        if (!element || fail) {
                            return DetailsResult::Failure(ErrorCode::OutOfMemory);
                        }

                        editor::AssetDetailsContent content;
                        content.element = SharedPtr<ui::Element>(element.Value());
                        content.release =
                            Delegate<void()>::CreateLambda([this]() noexcept { ++released; });
                        return DetailsResult::Success(Move(content));
                    }),
                .lease = {}};
    }

    uint32 made = 0;
    uint32 released = 0;
    usize layouts = 0;
    bool fail = false;
};

// 창 재료다.
struct WindowBench {
    explicit WindowBench(Scene& scene) noexcept
        : extensions(scene.allocator), bindings(scene.allocator) {
        auto registered = extensions.RegisterAssetDetails(details.Make(scene.allocator));
        ready = registered.IsOk();
        if (ready) {
            token = Move(registered.Value());
        }
    }

    editor::AssetDetailsArgs DetailsArgs(Scene& scene, bool skeletal) const noexcept {
        editor::AssetDetailsArgs args;
        args.allocator = &scene.allocator;
        args.document = skeletal ? scene.bodyDoc : scene.boxDoc;
        args.commands = &scene.commands;
        args.object = skeletal ? scene.body : scene.box;
        args.shaper = scene.shaper;
        args.assets = &scene.assets.session;
        return args;
    }

    DetailsCounter details;
    editor::ShellExtensions extensions;
    ui::BindingManager bindings;
    editor::ShellExtensionToken token;
    bool ready = false;
};

} // namespace

// 고른 천이 없으면 천 목록과 안내 글만 보인다. 천을 누르면 마스크·설정 영역과 LOD 콤보, Details가
// 보이고 첫 마스크를 고른다. 고르기는 기록되지 않는다.
TEST(MeshClothingPanel_SelectionShowsAreas) {
    PanelBench bench;
    REQUIRE(bench.ready);
    ClothingPanel& panel = *bench.panel;
    const usize before = bench.UndoCount();
    CHECK(PanelBench::Shows(bench.Data(), Cloak, "Cloak"));
    CHECK(PanelBench::Shows(bench.Data(), Belt, "Belt"));
    CHECK(Collapsed(*bench.Data().EmptyLabel()));
    CHECK(Collapsed(*panel.MaskArea()) && Collapsed(*panel.DeformerArea()));
    CHECK(Collapsed(*panel.LodCombo()));
    CHECK(!panel.AddMaskButton()->IsEnabled());
    CHECK(FindText(panel.DetailsSwitcher()->ActiveChild(),
                   "Select clothing data to edit its settings.") != nullptr);

    bench.Click(*bench.Data().FindRow(Cloak));
    CHECK(bench.state->ClothIndex() == Cloak && bench.state->MaskIndex() == Reach);
    CHECK(!Collapsed(*panel.MaskArea()) && !Collapsed(*panel.DeformerArea()));
    CHECK(!Collapsed(*panel.LodCombo()) && panel.AddMaskButton()->IsEnabled());
    CHECK(FindText(panel.DetailsSwitcher()->ActiveChild(),
                   "Select clothing data to edit its settings.") == nullptr);
    CHECK(bench.Data().List()->SelectedKey() == Optional<uint64>(1u));
    CHECK(PanelBench::Shows(bench.Masks(), Reach, "Reach"));
    CHECK(PanelBench::Shows(bench.Masks(), Loose, "Loose"));
    CHECK(bench.Masks().List()->SelectedKey() == Optional<uint64>(1u));
    CHECK(ShowsAs(bench.Masks().FindRow(Reach)->Target()->BoundText(), "Max Distance"));

    bench.Click(*bench.Data().FindRow(Belt));
    CHECK(bench.state->ClothIndex() == Belt);
    CHECK(bench.Masks().FindRow(0) == nullptr);
    CHECK(!Collapsed(*bench.Masks().EmptyLabel()));
    CHECK(ShowsAs(bench.Masks().EmptyLabel()->BoundText(), "No masks available"));
    CHECK(bench.UndoCount() == before);
    CHECK(bench.synced != 0u);
}

// LOD 콤보는 천의 LOD를 보이고 고르면 그 LOD의 마스크를 보인다.
TEST(MeshClothingPanel_LodCombo) {
    PanelBench bench;
    REQUIRE(bench.ready);
    bench.state->SelectCloth(Cloak);
    bench.Frames();
    ui::ComboButton& combo = *bench.panel->LodCombo();
    CHECK(FindText(&combo, "LOD0") != nullptr);
    REQUIRE(combo.Open());
    bench.Frame();
    CHECK(PanelBench::Entry(combo, "LOD0") != nullptr);
    CHECK(PanelBench::Entry(combo, "LOD2") == nullptr);
    ui::MenuRow* second = PanelBench::Entry(combo, "LOD1");
    REQUIRE(second != nullptr);
    second->Invoke();
    combo.Close();
    bench.Frames();
    CHECK(bench.state->LodIndex() == 1u);
    CHECK(FindText(&combo, "LOD1") != nullptr);
    CHECK(PanelBench::Shows(bench.Masks(), 0, "Air"));
    CHECK(bench.Masks().FindRow(1) == nullptr);
}

// F2로 칸을 열고 친 이름을 Enter로 확정한다. 빈 이름과 "None"은 오류를 보이고 확정되지 않는다.
// Esc는 되돌린다. 읽기 전용이면 열리지 않는다.
TEST(MeshClothingPanel_RenameInPlace) {
    PanelBench bench;
    REQUIRE(bench.ready);
    bench.Click(*bench.Data().FindRow(Cloak));
    const usize before = bench.UndoCount();
    bench.Key(input::Key::F2);
    REQUIRE(PanelBench::Editing(bench.Data(), Cloak));
    ui::EditableTextBox& box = *bench.Data().FindRow(Cloak)->Editor()->Box();
    box.Editor().SelectAllText();
    bench.Type("None");
    CHECK(box.HasError() && ShowsAs(box.ErrorText(), "\"None\" cannot be used as a name."));
    box.Editor().SelectAllText();
    bench.Type(" ");
    CHECK(box.HasError() && ShowsAs(box.ErrorText(), "Clothing data must have a name."));
    bench.Key(input::Key::Enter);
    CHECK(PanelBench::Editing(bench.Data(), Cloak));
    CHECK(bench.UndoCount() == before);

    box.Editor().SelectAllText();
    bench.Type("Cape");
    CHECK(!box.HasError());
    bench.Key(input::Key::Enter);
    CHECK(PanelBench::Shows(bench.Data(), Cloak, "Cape"));
    CHECK(bench.UndoCount() == before + 1 && bench.UndoTitle() == "Rename Clothing Data.");
    CHECK(bench.state->ClothIndex() == Cloak);

    bench.Key(input::Key::F2);
    REQUIRE(PanelBench::Editing(bench.Data(), Cloak));
    bench.Type("Gone");
    bench.Key(input::Key::Escape);
    CHECK(PanelBench::Shows(bench.Data(), Cloak, "Cape"));
    CHECK(bench.UndoCount() == before + 1);

    // 메뉴로 마스크 이름을 바꾼다. 빈 이름은 오류다.
    REQUIRE(bench.Invoke(bench.Masks(), Loose, "Rename"));
    REQUIRE(PanelBench::Editing(bench.Masks(), Loose));
    ui::EditableTextBox& maskBox = *bench.Masks().FindRow(Loose)->Editor()->Box();
    maskBox.Editor().SelectAllText();
    bench.Key(input::Key::Backspace);
    CHECK(maskBox.HasError() && ShowsAs(maskBox.ErrorText(), "A mask must have a name."));
    bench.Type("none");
    CHECK(maskBox.HasError() && ShowsAs(maskBox.ErrorText(), "\"None\" cannot be used as a name."));
    maskBox.Editor().SelectAllText();
    bench.Type("Hem");
    bench.Key(input::Key::Enter);
    CHECK(PanelBench::Shows(bench.Masks(), Loose, "Hem"));
    CHECK(bench.UndoTitle() == "Rename Mask");

    bench.scene.bodyDoc->SetReadOnly(true);
    CHECK(!bench.Data().CanRename() && !bench.Data().CanDelete());
    bench.Data().BeginRename(Cloak, SectionTestUser);
    bench.Frames();
    CHECK(!PanelBench::Editing(bench.Data(), Cloak));
    bench.scene.bodyDoc->SetReadOnly(false);
}

// 고치는 동안 문서가 바뀌면: 항목 수가 같으면 고치던 칸이 남고, 다르면 버린다(옛 이름이 다른 항목에
// 쓰이지 않는다).
TEST(MeshClothingPanel_EditingDuringOutsideChanges) {
    PanelBench bench;
    REQUIRE(bench.ready);
    bench.state->SelectCloth(Belt);
    bench.Frames();
    bench.Data().BeginRename(Belt, SectionTestUser);
    bench.Frames();
    REQUIRE(PanelBench::Editing(bench.Data(), Belt));
    bench.Type("Sash");
    REQUIRE(bench.state->Editing().RenameCloth(Cloak, "Cape"));
    bench.Frames();
    CHECK(PanelBench::Editing(bench.Data(), Belt));
    CHECK(PanelBench::Shows(bench.Data(), Cloak, "Cape"));

    const usize before = bench.UndoCount();
    REQUIRE(bench.state->Editing().DeleteCloth(Cloak));
    bench.Frames();
    CHECK(PanelBench::Shows(bench.Data(), 0, "Belt"));
    CHECK(bench.Data().FindRow(1) == nullptr);
    CHECK(bench.UndoCount() == before + 1);

    // 고치던 이름이 밖에서 바뀌면 취소한 뒤 새 이름을 보인다.
    bench.Data().BeginRename(0, SectionTestUser);
    bench.Frames();
    REQUIRE(PanelBench::Editing(bench.Data(), 0));
    REQUIRE(bench.state->Editing().RenameCloth(0, "Strap"));
    bench.Frames();
    REQUIRE(PanelBench::Editing(bench.Data(), 0));
    bench.Key(input::Key::Escape);
    CHECK(PanelBench::Shows(bench.Data(), 0, "Strap"));
    CHECK(bench.UndoCount() == before + 2);
}

// 마스크 이름을 고치다 다른 천을 누르면 이름은 옛 천의 마스크에 확정되고 초점은 누른 목록으로 간다.
// 그래서 Delete 키가 마스크가 아니라 고른 천을 지운다.
TEST(MeshClothingPanel_RenameThenPickCloth) {
    PanelBench bench;
    REQUIRE(bench.ready);
    bench.Click(*bench.Data().FindRow(Cloak));
    REQUIRE(bench.Invoke(bench.Masks(), Loose, "Rename"));
    REQUIRE(PanelBench::Editing(bench.Masks(), Loose));
    bench.Masks().FindRow(Loose)->Editor()->Box()->Editor().SelectAllText();
    bench.Type("Hem");
    const usize before = bench.UndoCount();
    WarningCapture warnings;
    bench.Click(*bench.Data().FindRow(Belt));
    CHECK(warnings.Take() == 0u);
    CHECK(bench.UndoCount() == before + 1 && bench.UndoTitle() == "Rename Mask");
    CHECK(NameIs(bench.scene, bench.state->Snapshot().cloths[Cloak].lods[0].masks[Loose].name,
                 "Hem"));
    CHECK(bench.state->ClothIndex() == Belt);
    CHECK(bench.Data().List()->SelectedKey() == Optional<uint64>(2u));
    CHECK(bench.Masks().FindRow(0) == nullptr);
    CHECK(bench.app.GetFocus(SectionTestUser).Get() == bench.Data().List());

    bench.Key(input::Key::Delete);
    CHECK(bench.UndoTitle() == "Delete Clothing Data.");
    REQUIRE(bench.state->Snapshot().cloths.Size() == 1u);
    CHECK(PanelBench::Shows(bench.Data(), 0, "Cloak"));
}

// Delete 키와 천 메뉴의 Delete·"Delete LOD{n}"이다. LOD가 하나면 LOD 항목이 없다. 행이 아닌 자리는
// 메뉴를 열지 않는다.
TEST(MeshClothingPanel_DeleteCloths) {
    PanelBench bench;
    REQUIRE(bench.ready);
    CHECK(bench.MenuEntry(bench.Data(), Belt, "Delete") != nullptr);
    CHECK(bench.state->ClothIndex() == Belt);
    CHECK(PanelBench::Entry(*bench.Data().ContextMenu(), "Delete LOD0") == nullptr);
    bench.Data().ContextMenu()->Close();
    bench.Frames();

    CHECK(bench.Invoke(bench.Data(), Cloak, "Delete LOD1"));
    CHECK(bench.UndoTitle() == "Delete the last Clothing Data LOD.");
    CHECK(bench.state->Snapshot().cloths[Cloak].lods.Size() == 1u);

    bench.Click(*bench.Data().FindRow(Cloak));
    bench.Key(input::Key::Delete);
    CHECK(bench.UndoTitle() == "Delete Clothing Data.");
    CHECK(PanelBench::Shows(bench.Data(), 0, "Belt"));
    CHECK(Collapsed(*bench.panel->MaskArea()));

    CHECK(bench.Invoke(bench.Data(), 0, "Delete"));
    CHECK(bench.state->Snapshot().cloths.IsEmpty());
    CHECK(!Collapsed(*bench.Data().EmptyLabel()));
    CHECK(ShowsAs(bench.Data().EmptyLabel()->BoundText(), "No Assets Available"));
    bench.Click(bench.Data(), input::MouseButton::Right);
    CHECK(!bench.Data().ContextMenu()->IsOpen());
}

// Rebuild Asset Parameter Masks는 늘 보이고 LOD가 둘 이상일 때 켜진다. LOD 0의 마스크가 아래 LOD로
// 가고 실행 취소 하나다.
TEST(MeshClothingPanel_RebuildMasks) {
    constexpr StringView Rebuild = "Rebuild Asset Parameter Masks";
    PanelBench bench;
    REQUIRE(bench.ready);
    const usize before = bench.UndoCount();
    ui::MenuRow* disabled = bench.MenuEntry(bench.Data(), Belt, Rebuild);
    REQUIRE(disabled != nullptr);
    CHECK(!disabled->IsEnabled());
    bench.Data().ContextMenu()->Close();
    bench.Frames();

    CHECK(bench.Invoke(bench.Data(), Cloak, Rebuild));
    CHECK(bench.UndoCount() == before + 1 && bench.UndoTitle() == Rebuild);
    CHECK(bench.scene.ReadBody([&](const SkeletalMesh& mesh) noexcept {
        const Array<ClothWeightMap>& masks = mesh.clothing[Cloak].lods[1].weightMaps;
        return masks.Size() == 3 && NameIs(bench.scene, masks[Reach].name, "Reach") &&
               masks[Reach].enabled && masks[Reach].values[0] == 5.0f &&
               masks[Spare].values[2] == 7.0f;
    }));
}

// 마스크 더하기는 새 마스크를 고르고 이름 칸을 연다. 켜기 칸은 대상이 없으면 꺼지고, 켜면 대상이
// 같은 다른 마스크가 꺼진다. 메뉴로 대상을 정하고 베끼고 지운다.
TEST(MeshClothingPanel_Masks) {
    PanelBench bench;
    REQUIRE(bench.ready);
    bench.state->SelectCloth(Cloak);
    bench.Frames();
    ClothMaskList& masks = bench.Masks();
    CHECK(masks.FindRow(Reach)->Check()->IsEnabled());
    CHECK(!masks.FindRow(Loose)->Check()->IsEnabled());
    bench.Click(*masks.FindRow(Spare)->Check());
    CHECK(bench.UndoTitle() == "Enable Mask");
    CHECK(masks.FindRow(Spare)->Check()->GetState() == ui::CheckState::Checked);
    CHECK(masks.FindRow(Reach)->Check()->GetState() == ui::CheckState::Unchecked);

    CHECK(bench.InvokeSub(masks, Loose, "Set Target", "Backstop Distance"));
    CHECK(bench.state->MaskIndex() == Loose);
    CHECK(bench.UndoTitle() == "Set clothing parameter mask target.");
    CHECK(ShowsAs(masks.FindRow(Loose)->Target()->BoundText(), "Backstop Distance"));
    CHECK(masks.FindRow(Loose)->Check()->IsEnabled());

    // 자기 자신은 베낄 원본이 아니다.
    CHECK(!bench.InvokeSub(masks, Loose, "Copy From Mask", "Loose"));
    CHECK(bench.InvokeSub(masks, Loose, "Copy From Mask", "Spare"));
    CHECK(bench.UndoTitle() == "Copy Mask.");
    CHECK(bench.scene.ReadBody([](const SkeletalMesh& mesh) noexcept {
        return mesh.clothing[Cloak].lods[0].weightMaps[Loose].values[0] == 7.0f;
    }));

    bench.Click(*bench.panel->AddMaskButton());
    REQUIRE(PanelBench::Editing(masks, 3));
    CHECK(bench.state->MaskIndex() == 3u);
    bench.Type("Trim");
    bench.Key(input::Key::Enter);
    CHECK(PanelBench::Shows(masks, 3, "Trim"));
    bench.Key(input::Key::Delete);
    CHECK(bench.UndoTitle() == "Delete clothing parameter mask.");
    CHECK(masks.FindRow(3) == nullptr);
    CHECK(bench.state->MaskIndex() == Loose);
}

// Add Clothing은 에셋 선택기가 있을 때 켜진다. 스킨 메시 목록에서 편집 중인 메시를 빼고, 하나를
// 고르면 그 천을 더하고 메뉴를 닫는다. 같은 메뉴의 두 번째 고름은 무시한다. 열 수 없는 에셋은
// 알리기만 한다. 놓으면 메뉴가 닫힌다.
TEST(MeshClothingPanel_AddClothing) {
    PanelBench bench;
    REQUIRE(bench.ready);
    REQUIRE(AddRigCloth(bench.scene, "Hood"));
    Allocator& allocator = bench.scene.allocator;
    ui::ActionButton& button = *bench.panel->AddMenu()->Button();
    CHECK(!button.IsEnabled() && button.GetText() == "Add Clothing");

    // 설정의 types는 만드는 동안만 산다.
    struct Seen {
        editor::AssetPickerConfig config{};
        uint32 made = 0;
        bool skeletalOnly = false;
    };

    Seen seen;
    editor::ShellExtensions extensions(allocator);
    Allocator* memory = &allocator;
    auto picker = extensions.RegisterAssetPicker(
        {.make = editor::AssetPickerFactory::CreateLambda(
             [memory, &seen](const editor::AssetPickerArgs&,
                             editor::AssetPickerConfig&& config) noexcept {
                 ++seen.made;
                 seen.skeletalOnly =
                     config.types.Size() == 1 && config.types[0] == ObjectTypeIdOf<SkeletalMesh>();
                 seen.config = Move(config);
                 seen.config.types = {};
                 auto frame = SharedPtr<ui::Frame>::TryMake(*memory, *memory);
                 return frame ? Result<SharedPtr<ui::Element>>::Success(
                                    SharedPtr<ui::Element>(frame.Value()))
                              : Result<SharedPtr<ui::Element>>::Failure(frame.Error());
             }),
         .lease = {}});
    REQUIRE(picker.IsOk());
    bench.browsing.SetPickerSource(&extensions, {.allocator = &allocator,
                                                 .assets = &bench.scene.assets.session,
                                                 .shaper = bench.scene.shaper});
    bench.state->SelectCloth(Cloak);
    bench.Frames();
    REQUIRE(button.IsEnabled());

    bench.Click(button);
    REQUIRE(button.IsOpen() && seen.made == 1u);
    CHECK(seen.skeletalOnly && seen.config.focusSearch &&
          seen.config.selection == editor::AssetPickerSelectionMode::Single &&
          seen.config.view == editor::AssetPickerViewMode::List);
    CHECK(seen.config.filter.Execute(FixedId(RigId)) &&
          !seen.config.filter.Execute(FixedId(BodyId)));
    const usize before = bench.UndoCount();
    const AssetId rig[] = {FixedId(RigId)};
    seen.config.onSelected.Execute(rig);
    bench.Frames();
    CHECK(!button.IsOpen());
    CHECK(bench.UndoCount() == before + 1 &&
          bench.UndoTitle() == "Creating clothing asset from another asset.");
    CHECK(bench.state->Snapshot().cloths.Size() == 3 && bench.state->ClothIndex() == Cloak);
    CHECK(PanelBench::Shows(bench.Data(), 2, "Hood"));
    seen.config.onConfirmed.Execute(rig);
    CHECK(bench.UndoCount() == before + 1);

    // 색인에 없는 에셋이다.
    bench.Click(button);
    REQUIRE(button.IsOpen() && seen.made == 2u);
    const AssetId missing[] = {FixedId(MissingMeshId)};
    {
        WarningCapture warnings;
        seen.config.onSelected.Execute(missing);
        CHECK(warnings.Take() != 0u);
    }

    bench.Frames();
    CHECK(!button.IsOpen() && bench.UndoCount() == before + 1 && bench.window.notices == 1u);
    CHECK(bench.window.notice.View() == "The clothing data could not be copied from the asset.");

    bench.Click(button);
    REQUIRE(button.IsOpen());
    bench.panel->Disconnect();
    CHECK(!button.IsOpen() && !button.IsEnabled());
    seen.config.onSelected.Execute(rig);
    CHECK(bench.UndoCount() == before + 1);
    bench.browsing.SetPickerSource(nullptr, {});
}

// 정점 색이 없는 천 LOD면 하위 메뉴가 꺼진다. 판의 채널과 배율이 마스크에 닿고, Copy가 메뉴를 닫고
// 실행 취소 하나를 남긴다. 채널을 골라도 메뉴는 열려 있다. 값이 그대로면 기록하지 않는다.
TEST(MeshClothingPanel_CopyFromVertexColor) {
    PanelBench bench;
    REQUIRE(bench.ready);
    bench.state->SelectCloth(Cloak);
    bench.Frames();
    ui::MenuAnchor& menu = *bench.Masks().ContextMenu();
    ui::MenuRow* disabled = bench.MenuEntry(bench.Masks(), Loose, VertexColorLabel);
    REQUIRE(disabled != nullptr);
    CHECK(!disabled->IsEnabled());
    menu.Close();
    bench.Frames();

    REQUIRE(bench.PaintColors(Color(255, 51, 0, 102)));
    const usize before = bench.UndoCount();
    ClothVertexColorPanel* panel = bench.OpenVertexColors();
    REQUIRE(panel != nullptr);
    CHECK(FindText(panel, "Copy Vertex Colors") != nullptr);
    CHECK(panel->Channel()->SelectedIndex() == 0);
    CHECK(panel->ScalingFactor()->Value() == Optional<double>(1.0));
    bench.Click(*panel->CopyButton());
    CHECK(!menu.IsOpen());
    CHECK(bench.UndoCount() == before + 1 && bench.UndoTitle() == VertexColorLabel);
    CHECK(bench.LooseValue() == 1.0f);

    panel = bench.OpenVertexColors();
    REQUIRE(panel != nullptr);
    ui::ComboBox& channel = *panel->Channel()->Combo();
    bench.Click(channel);
    ui::Button* green = FindPart<ui::Button>(channel.MenuContent(), [](ui::Button& row) noexcept {
        return FindText(&row, "Green") != nullptr;
    });
    REQUIRE(green != nullptr);
    bench.Click(*green);
    REQUIRE(menu.IsOpen());
    CHECK(panel->Channel()->SelectedIndex() == 1);
    CHECK(TypeNumber(*panel->ScalingFactor(), "10"));
    bench.Click(*panel->CopyButton());
    CHECK(bench.UndoCount() == before + 2);
    CHECK(math::Abs(bench.LooseValue() - 2.0f) <= 1.0e-5f);

    // 같은 값을 다시 옮기면 기록하지 않는다(파랑 0 × 배율, 두 번).
    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(bench.state->Editing().CopyMaskFromVertexColor(Cloak, 0, Loose,
                                                               ClothColorChannel::Blue, 4.0f));
        CHECK(bench.UndoCount() == before + 3);
    }

    CHECK(bench.LooseValue() == 0.0f);
    REQUIRE(bench.scene.commands.Undo(bench.scene.Header(bench.scene.bodyDoc)).IsSuccess());
    CHECK(math::Abs(bench.LooseValue() - 2.0f) <= 1.0e-5f);

    // 판을 연 뒤 천이 바뀌면 메뉴만 닫히고 Warning 하나다.
    panel = bench.OpenVertexColors();
    REQUIRE(panel != nullptr);
    REQUIRE(bench.state->Editing().RenameMask(Cloak, 0, Reach, "Moved"));
    const usize stale = bench.UndoCount();
    WarningCapture warnings;
    bench.Click(*panel->CopyButton());
    CHECK(warnings.Take() == 1u);
    CHECK(!menu.IsOpen() && bench.UndoCount() == stale);
    CHECK(math::Abs(bench.LooseValue() - 2.0f) <= 1.0e-5f);
}

// 메뉴를 연 뒤 천이 바뀌면 어느 항목도 고치거나 고르지 않고 Warning 하나를 남긴다.
TEST(MeshClothingPanel_StaleMenus) {
    struct Stale {
        bool masks;
        uint32 row;
        StringView entry;
        StringView sub;
        // 메뉴가 열린 동안 바꾸는 마스크 이름이다(매번 달라야 문서가 바뀐다).
        StringView rename;
    };

    const Stale cases[] = {
        {false, Cloak, "Rename", {}, "A"},
        {false, Cloak, "Delete", {}, "B"},
        {false, Cloak, "Delete LOD1", {}, "C"},
        {false, Cloak, "Rebuild Asset Parameter Masks", {}, "H"},
        {true, Loose, "Rename", {}, "D"},
        {true, Loose, "Delete", {}, "E"},
        {true, Loose, "Set Target", "Drag", "F"},
        {true, Loose, "Copy From Mask", "Spare", "G"},
    };
    PanelBench bench;
    REQUIRE(bench.ready);
    bench.state->SelectCloth(Cloak);
    bench.Frames();
    for (const Stale& stale : cases) {
        const ClothList& list = stale.masks ? static_cast<const ClothList&>(bench.Masks())
                                            : static_cast<const ClothList&>(bench.Data());
        ui::MenuRow* entry = bench.MenuEntry(list, stale.row, stale.entry);
        REQUIRE(entry != nullptr);
        if (!stale.sub.IsEmpty()) {
            REQUIRE(entry->OpenSubMenuFocused(SectionTestUser));
            bench.Frame();
            entry = PanelBench::Entry(*entry, stale.sub);
            REQUIRE(entry != nullptr);
        }

        REQUIRE(bench.state->Editing().RenameMask(Cloak, 0, Reach, stale.rename));
        const usize before = bench.UndoCount();
        WarningCapture warnings;
        entry->Invoke();
        bench.Frames();
        CHECK(warnings.Take() == 1u);
        CHECK(bench.UndoCount() == before);
        CHECK(!PanelBench::Editing(list, stale.row));
    }

    ui::ComboButton& combo = *bench.panel->LodCombo();
    REQUIRE(combo.Open());
    bench.Frame();
    ui::MenuRow* second = PanelBench::Entry(combo, "LOD1");
    REQUIRE(second != nullptr);
    REQUIRE(bench.state->Editing().RenameMask(Cloak, 0, Reach, "H"));
    WarningCapture warnings;
    second->Invoke();
    CHECK(warnings.Take() == 1u);
    CHECK(bench.state->LodIndex() == 0u);
}

// 반경을 고치다 다른 천을 누르면 값은 고치던 천에 확정되고 새로 고른 천은 그대로다. 코드가 고르기를
// 바꿔 대상이 달라지면 값을 버리고 Warning이다.
TEST(MeshClothingPanel_RadiusThenPickCloth) {
    PanelBench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.state->Editing().SetDeformer(
        Cloak, 0, {.useMultipleInfluences = true, .skinningKernelRadius = 10.0f}));
    bench.state->SelectCloth(Cloak);
    bench.Frames();
    const auto radius = [&bench](uint32 cloth) noexcept {
        return bench.state->Snapshot().cloths[cloth].lods[0].deformer.skinningKernelRadius;
    };
    const float belt = radius(Belt);
    ui::SpinBox* spin = bench.panel->Deformer()->SearchRadius()->Spin();
    REQUIRE(spin != nullptr);
    const auto begin = [&](StringView text) noexcept {
        const bool focused = bench.app.SetFocus(SectionTestUser, *spin).IsOk();
        bench.Frames();
        if (!focused || !spin->IsEditing()) {
            return false;
        }

        spin->Editor()->SelectAllText();
        bench.Type(text);
        return true;
    };
    REQUIRE(begin("42.5"));
    const usize before = bench.UndoCount();
    WarningCapture warnings;
    bench.Click(*bench.Data().FindRow(Belt));
    CHECK(warnings.Take() == 0u);
    CHECK(!spin->IsEditing());
    CHECK(radius(Cloak) == 42.5f && radius(Belt) == belt);
    CHECK(bench.UndoCount() == before + 1);
    CHECK(bench.state->ClothIndex() == Belt);
    CHECK(bench.Data().List()->SelectedKey() == Optional<uint64>(2u));
    CHECK(bench.app.GetFocus(SectionTestUser).Get() == bench.Data().List());

    bench.Click(*bench.Data().FindRow(Cloak));
    REQUIRE(begin("77"));
    bench.state->SelectCloth(Belt);
    CHECK(bench.app.SetFocus(SectionTestUser, SharedPtr<ui::Element>{}));
    CHECK(warnings.Take() == 1u);
    CHECK(radius(Cloak) == 42.5f && radius(Belt) == belt);
    CHECK(bench.UndoCount() == before + 1);
}

// 렌더 매핑 설정 세 칸이다. 반경은 여러 영향을 켰을 때만 고친다. 값은 고른 천 LOD에 쓴다.
TEST(MeshClothingPanel_DeformerSettings) {
    PanelBench bench;
    REQUIRE(bench.ready);
    bench.state->SelectCloth(Cloak);
    bench.state->SelectLod(1);
    bench.Frames();
    ClothDeformerSettings& deformer = *bench.panel->Deformer();
    const auto lod = [&bench]() noexcept {
        return bench.state->Snapshot().cloths[Cloak].lods[1].deformer;
    };
    CHECK(!deformer.SearchRadius()->IsEnabled());
    Press(*deformer.MultipleInfluences());
    CHECK(lod().useMultipleInfluences && deformer.SearchRadius()->IsEnabled());
    CHECK(bench.UndoTitle() == "Set Mesh Proxy Deformer");
    const usize before = bench.UndoCount();
    CHECK(TypeNumber(*deformer.SearchRadius(), "42.5"));
    CHECK(lod().skinningKernelRadius == 42.5f);
    CHECK(bench.UndoCount() == before + 1);
    Press(*deformer.SmoothTransition());
    CHECK(lod().smoothTransition);
    CHECK(!bench.state->Snapshot().cloths[Cloak].lods[0].deformer.useMultipleInfluences);

    REQUIRE(bench.scene.commands.Undo(bench.scene.Header(bench.scene.bodyDoc)).IsSuccess());
    CHECK(deformer.SmoothTransition()->GetState() == ui::CheckState::Unchecked);
    bench.state->SelectLod(0);
    CHECK(deformer.MultipleInfluences()->GetState() == ui::CheckState::Unchecked);
    CHECK(!deformer.SearchRadius()->IsEnabled());
}

// Details는 고른 천의 설정만 필드 경로 행으로 보인다. 다른 천을 고르면 그 천을 고치고, 공유 설정은
// 모든 천에 퍼진다. 고른 천이 없으면 행이 없다.
TEST(MeshClothingPanel_ClothDetails) {
    ClothDetailsBench bench;
    REQUIRE(bench.ready);
    CHECK(bench.Source().RootCount() == 0u);
    bench.state->SelectCloth(Belt);
    bench.view->FlushPending();
    REQUIRE(bench.Source().RootCount() > 3u);
    CHECK(bench.RootName(0) == "Clothing");
    CHECK(bench.RootName(1) == "Mass Properties");
    CHECK(bench.view->FindField("SkeletalMesh/Clothing/physicsAsset").IsValid());
    CHECK(
        !bench.view->FindField("SkeletalMesh/Mass Properties/config.minPerParticleMass").IsValid());

    FieldValue density(bench.scene.allocator);
    density.kind = ValueKind::Float32;
    density.float32 = 0.75f;
    constexpr StringView DensityRow = "SkeletalMesh/Mass Properties/config.density";
    auto written = bench.view->FindField(DensityRow).Set(density);
    CHECK(written && written.Value().IsSuccess());
    CHECK(bench.scene.ReadBody([](const SkeletalMesh& mesh) noexcept {
        return mesh.clothing[Belt].config.density == 0.75f &&
               mesh.clothing[Cloak].config.density == 0.35f;
    }));

    bench.state->SelectCloth(Cloak);
    bench.view->FlushPending();
    density.float32 = 0.5f;
    written = bench.view->FindField(DensityRow).Set(density);
    CHECK(written && written.Value().IsSuccess());
    CHECK(bench.scene.ReadBody([](const SkeletalMesh& mesh) noexcept {
        return mesh.clothing[Belt].config.density == 0.75f &&
               mesh.clothing[Cloak].config.density == 0.5f;
    }));

    FieldValue count(bench.scene.allocator);
    count.kind = ValueKind::Int32;
    count.signedInteger = 4;
    written =
        bench.view->FindField("SkeletalMesh/Simulation/sharedConfig.subdivisionCount").Set(count);
    CHECK(written && written.Value().IsSuccess());
    CHECK(bench.scene.ReadBody([](const SkeletalMesh& mesh) noexcept {
        return mesh.clothing[Cloak].sharedConfig.subdivisionCount == 4 &&
               mesh.clothing[Belt].sharedConfig.subdivisionCount == 4;
    }));

    // 고른 천이 지워지면 행도 없어진다.
    REQUIRE(bench.state->Editing().DeleteCloth(Cloak));
    bench.view->FlushPending();
    CHECK(bench.Source().RootCount() == 0u);
}

// 탭 내용은 처음 부를 때 한 번 만들고, 세부 공장이 실패하면 다음에 다시 만든다. 놓은 뒤에는
// NotReady다.
TEST(MeshClothingTab_ContentLifetime) {
    Scene scene;
    REQUIRE(scene.ready && AddCloths(scene, true));
    WindowBench host(scene);
    REQUIRE(host.ready);
    ClothingTab tab(scene.allocator);
    CHECK(tab.Content().Error() == ErrorCode::NotReady);
    const ClothingTab::StartArgs args{.details = host.DetailsArgs(scene, true),
                                      .extensions = &host.extensions};
    CHECK(tab.Start({}).Error() == ErrorCode::InvalidArgument);
    REQUIRE(tab.Start(args));
    CHECK(tab.Start(args).Error() == ErrorCode::AlreadyExists);
    CHECK(tab.Panel() == nullptr && host.details.made == 0u);

    host.details.fail = true;
    CHECK(!tab.Content());
    CHECK(tab.Panel() == nullptr && tab.State() == nullptr);
    host.details.fail = false;
    auto content = tab.Content();
    REQUIRE(content);
    CHECK(content.Value().Get() == tab.Panel());
    CHECK(host.details.made == 2u && host.details.layouts == 1u);
    CHECK(tab.State()->Snapshot().cloths.Size() == 2u);
    auto again = tab.Content();
    CHECK(again && again.Value().Get() == content.Value().Get());
    CHECK(host.details.made == 2u);

    tab.Release();
    CHECK(host.details.released == 1u);
    CHECK(tab.Content().Error() == ErrorCode::NotReady);
    CHECK(tab.State()->Snapshot().cloths.IsEmpty());
    tab.Release();
    CHECK(host.details.released == 1u);
}

// 스킨 메시 창에만 있는 탭이고 기본 배치에는 없다. 닫았다 열어도 같은 내용과 고르기다. 창 내용을
// 놓으면 문서가 바뀌어도 상태가 따라가지 않는다.
TEST(MeshClothingTab_InWindow) {
    Scene scene;
    REQUIRE(scene.ready && AddCloths(scene, true));
    WindowBench host(scene);
    REQUIRE(host.ready);
    const auto build = [&](MeshEditorWindow& window, MeshEditorKind kind) noexcept {
        editor::AssetEditorArgs args;
        args.details = host.DetailsArgs(scene, kind == MeshEditorKind::Skeletal);
        args.bindings = &host.bindings;
        return window.Build({.kind = kind, .editor = &args, .extensions = &host.extensions}).IsOk();
    };
    const StringView id = editor::SkeletalMeshEditorClothingTab;

    MeshEditorWindow fixed(scene.allocator);
    REQUIRE(build(fixed, MeshEditorKind::Static));
    CHECK(fixed.Clothing() == nullptr);
    CHECK(!fixed.Docks()->OpenTab(id));

    MeshEditorWindow window(scene.allocator);
    REQUIRE(build(window, MeshEditorKind::Skeletal));
    ClothingTab* clothing = window.Clothing();
    REQUIRE(clothing != nullptr);
    CHECK(clothing->Panel() == nullptr);
    REQUIRE(window.Docks()->OpenTab(id));
    const ClothingPanel* panel = clothing->Panel();
    REQUIRE(panel != nullptr);
    clothing->State()->SelectCloth(Belt);
    REQUIRE(window.Docks()->CloseTab(id));
    REQUIRE(window.Docks()->OpenTab(id));
    CHECK(clothing->Panel() == panel);
    CHECK(clothing->State()->ClothIndex() == Belt);

    window.Release();
    CHECK(scene.EditBody(ClothFields, [&](SkeletalMesh& mesh) noexcept {
        mesh.clothing[Belt].name = scene.Intern("Sash");
    }));
    CHECK(clothing->State()->Snapshot().cloths.IsEmpty());
    fixed.Release();
}

} // namespace mesh_clothing_panel_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
