#include "LevelEditMenu.h"

#include "../LevelEditorLog.h"
#include "../Viewport/LevelViewportTracker.h"
#include "LevelSelectionDelete.h"
#include "LevelSelectionDuplicate.h"

#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Shell/ShellMenuNames.h>
#include <Localization/Loc.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Menus/MenuBuilder.h>

namespace rocks::editor {

namespace level_edit_menu_file {

namespace {

constexpr TextLiteral EditHeadingText = Loc("LevelEditor.MainMenu.Edit.Main", "Edit");

} // namespace

} // namespace level_edit_menu_file

using namespace level_edit_menu_file;

LevelEditMenu::LevelEditMenu(Allocator& allocator) noexcept : allocator_(allocator) {
}

Result<void> LevelEditMenu::Register(MenuRegistry& registry, const MenuOwnerToken& owner,
                                     const Args& args) noexcept {
    ROCKS_ASSERT(args.commands != nullptr);
    auto deletion = UniquePtr<LevelDeletion>::TryMake(allocator_, allocator_);
    if (!deletion) {
        return Result<void>::Failure(deletion.Error());
    }

    args_ = args;
    deletion_ = Move(deletion.Value());
    LevelEditMenu* self = this;
    return registry.AddDynamicSection(
        owner, ShellEditMenuName,
        {.name = LevelEditMenuSection,
         .heading = Text(EditHeadingText),
         .insert = {.position = MenuInsertPosition::After, .target = ShellEditHistorySection}},
        {.menu = MenuDynamicFill::CreateLambda(
             [self](ui::MenuBuilder& menu, const MenuFillContext& fill) noexcept {
                 return self->Fill(menu, fill);
             })});
}

void LevelEditMenu::Stop() noexcept {
    deletion_.Reset();
    context_ = {};
    args_ = {};
}

Result<void> LevelEditMenu::Fill(ui::MenuBuilder& menu, const MenuFillContext& fill) noexcept {
    // 레벨 편집 문맥이 없는 채우기(셸 밖 시험 메뉴)는 비운다.
    const LevelEditorMenuContext* context = fill.Find<LevelEditorMenuContext>();
    if (context == nullptr || context->levels == nullptr || context->window == nullptr) {
        return Result<void>::Success();
    }

    context_ = *context;
    LevelEditMenu* self = this;
    edits_.Initialize(
        {.owner = context_.window,
         .modes = args_.modes,
         .tryout = context_.tryout,
         .isDraggingGizmo = Delegate<bool()>::CreateLambda([self]() noexcept {
             return self->args_.tracker != nullptr && self->args_.tracker->IsDraggingGizmo();
         }),
         .canDelete = Delegate<bool()>::CreateLambda([self]() noexcept {
             return CanDeleteLevelSelection(self->allocator_, *self->context_.levels,
                                            self->context_.tryout);
         }),
         .deleteSelection = Delegate<void()>::CreateLambda([self]() noexcept {
             self->deletion_->Run({.source = *self->context_.levels,
                                   .from = *self->context_.window,
                                   .shaper = self->context_.shaper});
         }),
         .canDuplicate = Delegate<bool()>::CreateLambda([self]() noexcept {
             return CanDuplicateLevelSelection(self->allocator_, *self->context_.levels,
                                               self->context_.tryout);
         }),
         .duplicateSelection = Delegate<void()>::CreateLambda([self]() noexcept {
             DuplicateLevelSelection(self->allocator_, *self->context_.levels, self->args_.tracker,
                                     self->context_.notifications);
         })});
    // UE Edit 메뉴와 같은 차례다. 모드가 받지 않는 것은 꺼진다.
    const struct {
        Guid command;
        EditorModeEdit edit;
    } items[] = {{GenericCutCommand, EditorModeEdit::Cut},
                 {GenericCopyCommand, EditorModeEdit::Copy},
                 {GenericPasteCommand, EditorModeEdit::Paste},
                 {GenericDuplicateCommand, EditorModeEdit::Duplicate},
                 {GenericDeleteCommand, EditorModeEdit::Delete}};
    Result<void> added = Result<void>::Success();
    for (const auto& item : items) {
        if (added) {
            added = AddItem(menu, item.command, item.edit);
        }
    }

    return added;
}

Result<void> LevelEditMenu::AddItem(ui::MenuBuilder& menu, Guid id, EditorModeEdit edit) noexcept {
    const ui::CommandSet* set = args_.commands->FindSet(GenericCommandSetName);
    const ui::CommandInfo* info = set != nullptr ? set->Find(id) : nullptr;
    if (info == nullptr) {
        if (!missingCommandWarned_) {
            missingCommandWarned_ = true;
            Log::Warning(LogLevelEditor,
                         "The Edit menu has no command definition in the set {Set}; the item is "
                         "left out",
                         GenericCommandSetName);
        }

        return Result<void>::Success();
    }

    menu.AddEntry(
        info->label.Clone(),
        ui::MenuAction{.execute = Delegate<void()>::CreateLambda(
                           [edits = &edits_, edit]() noexcept { edits->Run(edit); }),
                       .canExecute = Delegate<bool()>::CreateLambda(
                           [edits = &edits_, edit]() noexcept { return edits->CanRun(edit); }),
                       .toolTip = info->description.Clone()},
        ui::FirstValidChord(args_.commands->Bindings().Chords(*info)));
    return Result<void>::Success();
}

} // namespace rocks::editor
