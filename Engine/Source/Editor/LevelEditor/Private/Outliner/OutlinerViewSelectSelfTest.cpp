#include "OutlinerView.h"

#include "../LevelEditorLog.h"
#include "OutlinerViewWarnings.h"

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/Commands/CommandMenuItems.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/Menus/MenuBarItem.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Shell/ShellMenuNames.h>
#include <EditorFramework/Shell/ShellTryoutState.h>
#include <LevelEditor/LevelEditorIds.h>
#include <Localization/TextContext.h>
#include <ToolElements/Menus/MenuBar.h>
#include <ToolElements/Menus/MenuBarButton.h>
#include <UiCore/KeyEvent.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Menus/MenuHeading.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Menus/MenuSeparator.h>
#include <UiFramework/Text/TextLabel.h>

// 선택 명령 self-check다(Docs/Design/RocksStrata 36.4절 PA4a — 셸
// self-test의 Outliner 레벨 흐름에서): 주 메뉴 막대에서 Select가 Help 바로 앞이고, 막대에서 실제로
// 연 Select 메뉴의 행·구분선·단축키 칸과 Hierarchy 하위 메뉴가 UE와 같으며, 열린 행을 눌러 Select
// All·Unselect All, Outliner 키(OnKeyEvent)로 Select Immediate Children·Unselect All(Escape)이 레벨
// 선택을 바꾸고, Tryout 중에는 Escape를 창 목록에 넘긴다. Invert Selection은 단축키가 없어 명령으로
// 부른다.
namespace rocks::editor {

namespace {

// 구분선 자리 표시다(행 글과 겹치지 않는다).
constexpr StringView SelectMenuSelfTestSeparator = "|";

// Select 메뉴 항목 차례다(UE FLevelEditorMenu::RegisterSelectMenu — Hierarchy는 하위 메뉴 행).
constexpr StringView SelectMenuSelfTestItems[] = {"Select All",
                                                  "Unselect All",
                                                  "Invert Selection",
                                                  "Hierarchy",
                                                  SelectMenuSelfTestSeparator,
                                                  "All of Same Class"};

constexpr StringView SelectMenuSelfTestHierarchy = "Hierarchy";

// Hierarchy 하위 메뉴 행이다(머리 "Hierarchy" 다음).
constexpr StringView SelectMenuSelfTestHierarchyRows[] = {"Select Immediate Children",
                                                          "Select All Descendants"};

// 행 글과 그 단축키를 읽을 명령이다(단축키 칸은 지금 바인딩의 첫 chord — 재지정을 따른다).
struct SelectMenuSelfTestShortcut {
    StringView label;
    StringView set;
    Guid id;
};

constexpr SelectMenuSelfTestShortcut SelectMenuSelfTestShortcuts[] = {
    {"Select All", GenericCommandSetName, GenericSelectAllCommand},
    {"Unselect All", LevelEditorCommandSetName, LevelEditorSelectNoneCommand},
    {"Invert Selection", LevelEditorCommandSetName, LevelEditorInvertSelectionCommand},
    {"All of Same Class", LevelEditorCommandSetName, LevelEditorSelectAllOfSameClassCommand},
    {"Select Immediate Children", LevelEditorCommandSetName,
     LevelEditorSelectImmediateChildrenCommand},
    {"Select All Descendants", LevelEditorCommandSetName, LevelEditorSelectAllDescendantsCommand}};

// 메뉴 안의 보이는 항목 하나다(행·구분선·머리 가운데 하나).
struct SelectMenuSelfTestItem {
    ui::MenuRow* row = nullptr;
    ui::MenuHeading* heading = nullptr;
    bool separator = false;
};

// Tryout이 도는 것처럼 보이는 시험 상태다(키 양보 검사 동안만 메뉴 문맥에 둔다).
class OutlinerSelectSelfTestTryout final : public ShellTryoutState {
public:
    bool IsTryoutInProgress() const noexcept override {
        return true;
    }
};

// root 아래 메뉴 항목을 그린 차례(깊이 우선)로 모은다. 행 안으로는 들어가지 않는다.
bool CollectSelectMenuSelfTestItems(ui::Element* root,
                                    Array<SelectMenuSelfTestItem>& out) noexcept {
    if (root == nullptr) {
        return true;
    }

    if (auto* row = ui::ElementCast<ui::MenuRow>(root); row != nullptr) {
        return static_cast<bool>(out.TryPushBack({.row = row}));
    }

    if (auto* heading = ui::ElementCast<ui::MenuHeading>(root); heading != nullptr) {
        return static_cast<bool>(out.TryPushBack({.heading = heading}));
    }

    if (ui::ElementCast<ui::MenuSeparator>(root) != nullptr) {
        return static_cast<bool>(out.TryPushBack({.separator = true}));
    }

    for (usize i = 0; i < root->ChildCount(); ++i) {
        if (!CollectSelectMenuSelfTestItems(root->ChildAt(i), out)) {
            return false;
        }
    }

    return true;
}

// root 아래 첫 글자 레이블의 글이다(머리 글 — 없으면 빈 글).
StringView SelectMenuSelfTestFirstText(ui::Element* root) noexcept {
    if (root == nullptr) {
        return {};
    }

    if (auto* label = ui::ElementCast<ui::TextLabel>(root); label != nullptr) {
        return label->GetText();
    }

    for (usize i = 0; i < root->ChildCount(); ++i) {
        if (const StringView text = SelectMenuSelfTestFirstText(root->ChildAt(i));
            !text.IsEmpty()) {
            return text;
        }
    }

    return {};
}

StringView SelectMenuSelfTestItemText(const SelectMenuSelfTestItem& item) noexcept {
    if (item.row != nullptr) {
        return item.row->LabelText();
    }

    return item.separator ? SelectMenuSelfTestSeparator : SelectMenuSelfTestFirstText(item.heading);
}

ui::MenuRow* FindSelectMenuSelfTestRow(Span<const SelectMenuSelfTestItem> items,
                                       StringView label) noexcept {
    for (const SelectMenuSelfTestItem& item : items) {
        if (item.row != nullptr && item.row->LabelText() == label) {
            return item.row;
        }
    }

    return nullptr;
}

// root 아래 첫 메뉴 막대다(셸 주 창의 제목 줄 막대).
ui::MenuBar* FindSelectMenuSelfTestBar(ui::Element* root) noexcept {
    if (root == nullptr) {
        return nullptr;
    }

    if (auto* bar = ui::ElementCast<ui::MenuBar>(root); bar != nullptr) {
        return bar;
    }

    for (usize i = 0; i < root->ChildCount(); ++i) {
        if (ui::MenuBar* bar = FindSelectMenuSelfTestBar(root->ChildAt(i))) {
            return bar;
        }
    }

    return nullptr;
}

// row의 단축키 칸이 그 명령의 지금 바인딩 글과 같은지다(표에 없는 행은 거짓).
bool SelectMenuSelfTestShortcutMatches(EditorCommands& commands, const ui::MenuRow& row) noexcept {
    for (const SelectMenuSelfTestShortcut& shortcut : SelectMenuSelfTestShortcuts) {
        if (shortcut.label != row.LabelText()) {
            continue;
        }

        const ui::CommandSet* set = commands.FindSet(shortcut.set);
        const ui::CommandInfo* info = set != nullptr ? set->Find(shortcut.id) : nullptr;
        if (info == nullptr) {
            return false;
        }

        // 단축키 칸이 지금 바인딩의 단축키 Text인지다(Docs/Design/Localization 8.5절 LZ3k3b).
        auto expected = ui::KeyChordText(ui::FirstValidChord(commands.Bindings().Chords(*info)));
        if (!expected) {
            return false;
        }

        // 바인딩이 없으면 단축키 칸도 없다.
        return expected.Value().IsEmpty() ? row.KeybindingText().IsEmpty()
                                          : row.KeybindingText().IsIdentical(expected.Value());
    }

    return false;
}

} // namespace

bool OutlinerView::CheckSelectCommands(ObjectHandle parent, ObjectHandle child) noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView check) noexcept {
        if (!condition) {
            Log::Error(LogLevelEditor, "Shell self-test check failed: {Check}", check);
            passed = false;
        }

        return condition;
    };
    WorldDocument* document = session_.Document();
    if (!expect(document != nullptr && menus_ != nullptr && shellCommands_ != nullptr,
                "the selection check has an open level, menus and commands")) {
        return false;
    }

    // 막대: Select는 Help 바로 앞(UE ExtendMenuBar — Help 앞)이다.
    Array<MenuBarItem> barItems(allocator_);
    usize selectIndex = barItems.Size();
    usize helpIndex = barItems.Size();
    if (menus_->CollectBarMenus(ShellMainMenuName, barItems)) {
        for (usize i = 0; i < barItems.Size(); ++i) {
            selectIndex = barItems[i].menu == LevelEditorSelectMenuName ? i : selectIndex;
            helpIndex = barItems[i].menu == ShellHelpMenuName ? i : helpIndex;
        }
    }

    expect(!barItems.IsEmpty() && selectIndex + 1 == helpIndex && helpIndex + 1 == barItems.Size(),
           "the main menu has Select just before Help");

    // 셸 주 창의 막대에서 Select 메뉴를 실제로 연다(행은 메뉴가 열린 동안만 쓴다).
    ui::Element* root = this;
    while (root->Parent() != nullptr) {
        root = root->Parent();
    }

    ui::MenuBar* menuBar = FindSelectMenuSelfTestBar(root);
    Array<SelectMenuSelfTestItem> items(allocator_);
    const auto openSelect = [&]() noexcept {
        items.Clear();
        ui::MenuBarButton* button = menuBar != nullptr && selectIndex < menuBar->MenuCount()
                                        ? menuBar->Button(selectIndex)
                                        : nullptr;
        return button != nullptr && menuBar->OpenMenu(selectIndex, true).IsOk() &&
               CollectSelectMenuSelfTestItems(button->MenuContent(), items);
    };
    if (!expect(menuBar != nullptr && openSelect(), "the Select menu opens from the menu bar")) {
        return false;
    }

    bool sameItems =
        items.Size() == sizeof(SelectMenuSelfTestItems) / sizeof(SelectMenuSelfTestItems[0]);
    bool sameShortcuts = sameItems;
    for (usize i = 0; sameItems && i < items.Size(); ++i) {
        sameItems = SelectMenuSelfTestItemText(items[i]) == SelectMenuSelfTestItems[i];
        if (items[i].row != nullptr && !items[i].row->HasSubMenu()) {
            sameShortcuts =
                sameShortcuts && SelectMenuSelfTestShortcutMatches(*shellCommands_, *items[i].row);
        }
    }

    expect(sameItems, "the Select menu items are Select All, Unselect All, Invert Selection, "
                      "Hierarchy, a separator and All of Same Class");
    expect(sameShortcuts, "the Select menu shortcut column shows the bound chords");

    // Hierarchy 하위 메뉴: 머리 "Hierarchy"(대문자로 그린다 — UE Menu.Heading) 다음 두 행이다.
    ui::MenuRow* hierarchy = FindSelectMenuSelfTestRow(items.View(), SelectMenuSelfTestHierarchy);
    Array<SelectMenuSelfTestItem> subItems(allocator_);
    const bool subOpened = hierarchy != nullptr && hierarchy->HasSubMenu() &&
                           hierarchy->OpenSubMenuFocused(0).IsOk() &&
                           CollectSelectMenuSelfTestItems(hierarchy->MenuContent(), subItems);
    constexpr usize hierarchyRowCount =
        sizeof(SelectMenuSelfTestHierarchyRows) / sizeof(SelectMenuSelfTestHierarchyRows[0]);
    bool sameSub = subOpened && subItems.Size() == hierarchyRowCount + 1 &&
                   subItems[0].heading != nullptr &&
                   EqualsIgnoringAsciiCase(SelectMenuSelfTestItemText(subItems[0]),
                                           SelectMenuSelfTestHierarchy);
    for (usize i = 0; sameSub && i < hierarchyRowCount; ++i) {
        const SelectMenuSelfTestItem& item = subItems[i + 1];
        sameSub = item.row != nullptr &&
                  item.row->LabelText() == SelectMenuSelfTestHierarchyRows[i] &&
                  SelectMenuSelfTestShortcutMatches(*shellCommands_, *item.row);
    }

    // 실패하면 무엇이 보였는지 남긴다(조용한 실패 금지).
    if (!sameSub) {
        Log::Info(LogLevelEditor, "The Hierarchy submenu opened {Opened} with {Count} items",
                  subOpened, subItems.Size());
        for (const SelectMenuSelfTestItem& item : subItems) {
            // 단축키 칸은 원문 문맥으로 풀어 남긴다(진단 로그는 영어).
            const Text keys = item.row != nullptr ? item.row->KeybindingText() : Text();
            auto shown = keys.IsEmpty() ? Result<ResolvedText>::Success(ResolvedText())
                                        : ResolveText(keys, TextContextSnapshot::Source());
            if (!shown) {
                Log::Info(LogLevelEditor,
                          "Hierarchy submenu item '{Text}' shortcut could not be resolved: {Error}",
                          SelectMenuSelfTestItemText(item), ErrorCodeName(shown.Error()));
                continue;
            }

            Log::Info(LogLevelEditor, "Hierarchy submenu item '{Text}' shortcut '{Shortcut}'",
                      SelectMenuSelfTestItemText(item), shown.Value().value.View());
        }
    }

    expect(sameSub, "the Hierarchy submenu has its heading, Select Immediate Children and Select "
                    "All Descendants with their shortcuts");

    // 열린 행을 누른다: Select All → 둘, 다시 열어 Unselect All → 없음.
    if (ui::MenuRow* all = FindSelectMenuSelfTestRow(items.View(), "Select All")) {
        all->Invoke();
    }

    expect(document->Selection().Count() == 2 && document->Selection().Contains(parent) &&
               document->Selection().Contains(child),
           "Select All selects every actor of the level");
    ui::MenuRow* none =
        openSelect() ? FindSelectMenuSelfTestRow(items.View(), "Unselect All") : nullptr;
    if (none != nullptr) {
        none->Invoke();
    }

    expect(none != nullptr && document->Selection().Count() == 0,
           "Unselect All clears the selection");
    if (menuBar != nullptr) {
        menuBar->LeaveMenuMode();
    }

    // 키는 Outliner 키 경로(OnKeyEvent — Generic 목록 다음 레벨 목록)로 보낸다.
    const auto press = [this](Guid id) noexcept {
        const ui::KeyChord chord =
            levelCommands_ ? CommandShortcut(*levelCommands_, id) : ui::KeyChord{};
        const input::InputEvent event = input::InputEvent::KeyDown(chord.key);
        const ui::KeyEvent key{.input = event, .chord = chord};
        return chord.key != input::Key::None && OnKeyEvent(key).IsHandled();
    };
    const ObjectHandle parentOnly[] = {parent};
    WarnOutlinerCommand(OutlinerActions::Select(Target(), parentOnly),
                        "select the self-test parent");

    // Tryout 중에는 Escape(Tryout Stop 키)를 넘기고, 다른 선택 키는 그대로 돈다.
    OutlinerSelectSelfTestTryout tryout;
    const LevelEditorMenuContext savedContext = menuContext_;
    menuContext_.tryout = &tryout;
    expect(!press(LevelEditorSelectNoneCommand) && document->Selection().Count() == 1,
           "the Outliner passes Escape to the Tryout commands while a Tryout runs");
    expect(press(LevelEditorSelectImmediateChildrenCommand) && document->Selection().Count() == 2 &&
               document->Selection().Contains(child),
           "the Select Immediate Children key adds the attached child");
    menuContext_ = savedContext;
    expect(press(LevelEditorSelectNoneCommand) && document->Selection().Count() == 0,
           "the Escape key unselects all actors");
    expect(levelCommands_ && !levelCommands_->IsEnabled(LevelEditorSelectAllOfSameClassCommand),
           "All of Same Class is disabled without a selection");
    expect(levelCommands_ && levelCommands_->Execute(LevelEditorInvertSelectionCommand) &&
               document->Selection().Count() == 2,
           "Invert Selection selects the unselected actors");

    // 다음 단계(Rename·Delete)를 위해 자식 하나를 고른다.
    const ObjectHandle childOnly[] = {child};
    WarnOutlinerCommand(OutlinerActions::Select(Target(), childOnly), "select the self-test child");
    return passed;
}

} // namespace rocks::editor
