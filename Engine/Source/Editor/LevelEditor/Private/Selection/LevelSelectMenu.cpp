#include "LevelSelectMenu.h"

#include "../LevelEditorLog.h"
#include "../Outliner/OutlinerLevelTarget.h"

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/Selection/SelectionSet.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Shell/ShellMenuNames.h>
#include <LevelEditor/LevelEditorIds.h>
#include <Localization/Loc.h>
#include <UiFramework/Menus/MenuBuilder.h>

namespace rocks::editor {

namespace {

// 막대 항목 이름·글이다(UE ExtendMenuBar "Select" — LevelEditorMenu.cpp 321–328행).
constexpr StringView LevelSelectBarEntry = "Select";
constexpr TextLiteral LevelSelectMenuText = Loc("LevelEditor.MainMenu.Select", "Select");
// 동적 묶음 이름이다(UE 이름 없는 묶음 — 자리 대상이 되도록 이름을 둔다, 머리는 없다).
constexpr StringView LevelSelectSection = "Select";
// Hierarchy 하위 메뉴 글과 그 묶음 머리다(UE "Hierarchy" — LevelEditorMenu.cpp 826·831행).
constexpr TextLiteral LevelSelectHierarchyText =
    Loc("LevelEditor.MainMenu.Select.Hierarchy", "Hierarchy");
// All of Same Class 메뉴 글이다(UE AdvancedSelectAllActorsOfSameClassLabel — 847행).
constexpr TextLiteral LevelSelectSameClassText =
    Loc("LevelEditor.MainMenu.Select.AllOfSameClass", "All of Same Class");

} // namespace

LevelSelectMenu::LevelSelectMenu(Allocator& allocator) noexcept : allocator_(allocator) {
}

Result<void> LevelSelectMenu::Register(MenuRegistry& registry, const MenuOwnerToken& owner,
                                       EditorCommands& commands) noexcept {
    commands_ = &commands;
    auto registered = registry.RegisterMenu(owner, LevelEditorSelectMenuName);
    if (registered) {
        // UE는 Build·Select를 Help 앞에 단다(Select가 Build 뒤 — Rocks에는 Build 메뉴가 없다).
        registered = registry.AddEntry(
            owner, ShellMainMenuName, {},
            {.kind = MenuEntryKind::SubMenu,
             .name = LevelSelectBarEntry,
             .label = LevelSelectMenuText,
             .subMenu = LevelEditorSelectMenuName,
             .insert = {.position = MenuInsertPosition::Before, .target = ShellHelpBarEntry}});
    }

    if (registered) {
        LevelSelectMenu* self = this;
        registered = registry.AddDynamicSection(
            owner, LevelEditorSelectMenuName, {.name = LevelSelectSection},
            {.menu = MenuDynamicFill::CreateLambda(
                 [self](ui::MenuBuilder& menu, const MenuFillContext& fill) noexcept {
                     return self->Fill(menu, fill);
                 })});
    }

    return registered;
}

bool LevelSelectMenu::CanSelect(const LevelEditorMenuContext& context,
                                LevelSelectionKind kind) noexcept {
    if (context.levels == nullptr || !context.levels->IsOpen()) {
        return false;
    }

    const WorldDocument* document = context.levels->Document();
    return document != nullptr &&
           (!LevelSelection::NeedsSelection(kind) || document->Selection().Count() != 0);
}

CommandResult LevelSelectMenu::Select(Allocator& allocator, const LevelEditorMenuContext& context,
                                      LevelSelectionKind kind) noexcept {
    if (context.levels == nullptr) {
        CommandResult rejected;
        rejected.status = CommandStatus::Rejected;
        rejected.issue = CommandIssue::UnknownDocument;
        return rejected;
    }

    return LevelSelection::Apply(MakeOutlinerLevelTarget(allocator, *context.levels), kind);
}

Result<void> LevelSelectMenu::Fill(ui::MenuBuilder& menu, const MenuFillContext& fill) noexcept {
    // 레벨 편집 문맥이 없는 채우기(셸 밖 시험 메뉴)는 비운다.
    const LevelEditorMenuContext* context = fill.Find<LevelEditorMenuContext>();
    if (context == nullptr) {
        return Result<void>::Success();
    }

    auto added = AddItem(menu, *context, GenericCommandSetName, GenericSelectAllCommand, Text(),
                         LevelSelectionKind::All);
    if (added) {
        added = AddItem(menu, *context, LevelEditorCommandSetName, LevelEditorSelectNoneCommand,
                        Text(), LevelSelectionKind::None);
    }

    if (added) {
        added = AddItem(menu, *context, LevelEditorCommandSetName,
                        LevelEditorInvertSelectionCommand, Text(), LevelSelectionKind::Invert);
    }

    if (!added) {
        return added;
    }

    LevelSelectMenu* self = this;
    const LevelEditorMenuContext captured = *context;
    auto hierarchy =
        ui::MenuFill::TryCreateLambda(allocator_, [self, captured](ui::MenuBuilder& sub) noexcept {
            return self->FillHierarchy(sub, captured);
        });
    if (!hierarchy) {
        return Result<void>::Failure(hierarchy.Error());
    }

    menu.AddSubMenu(Text(LevelSelectHierarchyText), Move(hierarchy.Value()));
    menu.AddSeparator();
    return AddItem(menu, *context, LevelEditorCommandSetName,
                   LevelEditorSelectAllOfSameClassCommand, Text(LevelSelectSameClassText),
                   LevelSelectionKind::SameClass);
}

Result<void> LevelSelectMenu::FillHierarchy(ui::MenuBuilder& menu,
                                            const LevelEditorMenuContext& context) noexcept {
    menu.BeginSection(Text(LevelSelectHierarchyText));
    auto added =
        AddItem(menu, context, LevelEditorCommandSetName, LevelEditorSelectImmediateChildrenCommand,
                Text(), LevelSelectionKind::ImmediateChildren);
    if (added) {
        added = AddItem(menu, context, LevelEditorCommandSetName,
                        LevelEditorSelectAllDescendantsCommand, Text(),
                        LevelSelectionKind::AllDescendants);
    }

    return added;
}

Result<void> LevelSelectMenu::AddItem(ui::MenuBuilder& menu, const LevelEditorMenuContext& context,
                                      StringView setName, Guid id, const Text& label,
                                      LevelSelectionKind kind) noexcept {
    const ui::CommandSet* set = commands_ != nullptr ? commands_->FindSet(setName) : nullptr;
    const ui::CommandInfo* info = set != nullptr ? set->Find(id) : nullptr;
    if (info == nullptr) {
        Log::Warning(LogLevelEditor,
                     "The Select menu has no command definition in the set {Set}; the item is "
                     "left out",
                     setName);
        return Result<void>::Success();
    }

    // 모듈 객체·문맥 값·종류는 inline 한도를 넘는다 — allocator에 만든다.
    LevelSelectMenu* self = this;
    const LevelEditorMenuContext captured = context;
    auto execute = Delegate<void()>::TryCreateLambda(
        allocator_, [self, captured, kind]() noexcept { self->SelectFromMenu(captured, kind); });
    if (!execute) {
        return Result<void>::Failure(execute.Error());
    }

    auto canExecute = Delegate<bool()>::TryCreateLambda(
        allocator_, [captured, kind]() noexcept { return CanSelect(captured, kind); });
    if (!canExecute) {
        return Result<void>::Failure(canExecute.Error());
    }

    menu.AddEntry(label.IsEmpty() ? info->label.Clone() : label.Clone(),
                  ui::MenuAction{.execute = Move(execute.Value()),
                                 .canExecute = Move(canExecute.Value()),
                                 .toolTip = info->description.Clone()},
                  ui::FirstValidChord(commands_->Bindings().Chords(*info)));
    return Result<void>::Success();
}

void LevelSelectMenu::SelectFromMenu(const LevelEditorMenuContext& context,
                                     LevelSelectionKind kind) noexcept {
    const CommandResult selected = Select(allocator_, context, kind);
    if (!selected.IsSuccess()) {
        Log::Warning(LogLevelEditor,
                     "The selection could not be changed ({Status}, {Issue}, {Error})",
                     CommandStatusName(selected.status), CommandIssueName(selected.issue),
                     ErrorCodeName(selected.error));
    }
}

} // namespace rocks::editor
