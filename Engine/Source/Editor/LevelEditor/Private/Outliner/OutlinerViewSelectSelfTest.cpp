#include "OutlinerView.h"

#include "../LevelEditorLog.h"
#include "OutlinerViewWarnings.h"

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/Commands/CommandMenuItems.h>
#include <EditorFramework/Menus/MenuBarItem.h>
#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Shell/ShellMenuNames.h>
#include <LevelEditor/LevelEditorIds.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Popups/MenuAnchor.h>

// 선택 명령 self-check다(Docs/Design/RocksStrata/36-PlacementAndMenus.ko.md 36.4절 PA4a — 셸
// self-test의 Outliner 레벨 흐름에서): 주 메뉴 막대에서 Select가 Help 바로 앞이고, Select 메뉴 행
// 차례가 UE와 같으며, 행을 눌러 Select All·Unselect All, Outliner 키로 Select Immediate Children·
// Unselect All(Escape)·Invert Selection이 레벨 선택을 바꾼다.
namespace rocks::editor {

namespace {

// Select 메뉴 행 차례다(UE FLevelEditorMenu::RegisterSelectMenu — Hierarchy는 하위 메뉴 행).
constexpr StringView SelectMenuSelfTestRows[] = {"Select All", "Unselect All", "Invert Selection",
                                                 "Hierarchy", "All of Same Class"};

// root 아래 메뉴 행을 그린 차례(깊이 우선)로 모은다.
bool CollectSelectMenuSelfTestRows(ui::Element* root, Array<ui::MenuRow*>& out) noexcept {
    if (root == nullptr) {
        return true;
    }

    if (auto* row = ui::ElementCast<ui::MenuRow>(root); row != nullptr) {
        return static_cast<bool>(out.TryPushBack(row));
    }

    for (usize i = 0; i < root->ChildCount(); ++i) {
        if (!CollectSelectMenuSelfTestRows(root->ChildAt(i), out)) {
            return false;
        }
    }

    return true;
}

ui::MenuRow* FindSelectMenuSelfTestRow(Span<ui::MenuRow* const> rows, StringView label) noexcept {
    for (ui::MenuRow* row : rows) {
        if (row->LabelText() == label) {
            return row;
        }
    }

    return nullptr;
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
    if (!expect(document != nullptr && menus_ != nullptr && contextMenu_,
                "the selection check has an open level, menus and a menu anchor")) {
        return false;
    }

    // 막대: Select는 Help 바로 앞(UE ExtendMenuBar — Help 앞)이다.
    Array<MenuBarItem> bar(allocator_);
    usize selectIndex = bar.Size();
    usize helpIndex = bar.Size();
    if (menus_->CollectBarMenus(ShellMainMenuName, bar)) {
        for (usize i = 0; i < bar.Size(); ++i) {
            selectIndex = bar[i].menu == LevelEditorSelectMenuName ? i : selectIndex;
            helpIndex = bar[i].menu == ShellHelpMenuName ? i : helpIndex;
        }
    }

    expect(!bar.IsEmpty() && selectIndex + 1 == helpIndex && helpIndex + 1 == bar.Size(),
           "the main menu has Select just before Help");

    // Select 메뉴를 이 패널의 레벨 편집 문맥으로 채운다(셸 막대와 같은 문맥 값).
    auto context = ui::MenuContext::ForElement(allocator_, *this, shaper_, *contextMenu_);
    if (!expect(static_cast<bool>(context), "the Select menu has a menu context")) {
        return false;
    }

    ui::MenuBuilder menu(context.Value(), contextMenu_.Get());
    MenuFillContext fill;
    const bool filled =
        fill.Add(menuContext_).IsOk() && menus_->Fill(LevelEditorSelectMenuName, menu, fill).IsOk();
    // 행은 패널이 산 동안만 쓴다(이 함수 끝까지 쥔다).
    auto panel = menu.MakePanel();
    Array<ui::MenuRow*> rows(allocator_);
    const bool collected =
        filled && panel && CollectSelectMenuSelfTestRows(panel.Value().Get(), rows);
    bool sameRows = collected && rows.Size() == sizeof(SelectMenuSelfTestRows) /
                                                    sizeof(SelectMenuSelfTestRows[0]);
    for (usize i = 0; sameRows && i < rows.Size(); ++i) {
        sameRows = rows[i]->LabelText() == SelectMenuSelfTestRows[i];
    }

    expect(sameRows, "the Select menu rows are Select All, Unselect All, Invert Selection, "
                     "Hierarchy and All of Same Class");

    // 행을 누른다: Select All → 둘, Unselect All → 없음.
    if (ui::MenuRow* all = FindSelectMenuSelfTestRow(rows.View(), "Select All")) {
        all->Invoke();
    }

    expect(document->Selection().Count() == 2 && document->Selection().Contains(parent) &&
               document->Selection().Contains(child),
           "Select All selects every actor of the level");
    if (ui::MenuRow* none = FindSelectMenuSelfTestRow(rows.View(), "Unselect All")) {
        none->Invoke();
    }

    expect(document->Selection().Count() == 0, "Unselect All clears the selection");

    // 키: 부모만 고르고 Ctrl+Alt+D → 부모와 자식, Escape → 없음, Invert → 둘.
    const ObjectHandle parentOnly[] = {parent};
    WarnOutlinerCommand(OutlinerActions::Select(Target(), parentOnly),
                        "select the self-test parent");
    const auto press = [this](Guid id) noexcept {
        return levelCommands_ &&
               levelCommands_->Process(CommandShortcut(*levelCommands_, id), false);
    };
    expect(press(LevelEditorSelectImmediateChildrenCommand) && document->Selection().Count() == 2 &&
               document->Selection().Contains(child),
           "the Select Immediate Children key adds the attached child");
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
