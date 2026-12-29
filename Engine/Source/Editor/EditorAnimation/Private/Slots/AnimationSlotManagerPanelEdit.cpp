#include "../AssetName.h"
#include "../EditorAnimationLog.h"
#include "AnimationSlotEditTexts.h"
#include "AnimationSlotManagerPanel.h"
#include "AnimationSlotTree.h"

#include <Animation/Skeleton.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <EditorFramework/Commands/EditorCommands.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <Localization/Loc.h>
#include <Object/ObjectRegistry.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Popups/TextEntryPopup.h>

#include <Base/InitializerList.h>

// Slot Manager의 편집 부분이다: 메뉴, 이름 칸, 확인하고 묻기.
namespace rocks::editor {

namespace animation_slot_manager_edit {

constexpr TextLiteral GroupHeading = Loc("AnimationSlots.Menu.Group", "Slot Group Actions");
constexpr TextLiteral SlotHeading = Loc("AnimationSlots.Menu.Slot", "Slot Actions");
constexpr TextLiteral ManagerHeading = Loc("AnimationSlots.Menu.Manager", "Slot Manager Actions");
constexpr TextLiteral DeleteGroupText = Loc("AnimationSlots.Menu.DeleteGroup", "Delete Slot Group");
constexpr TextLiteral DeleteGroupToolTip =
    Loc("AnimationSlots.Menu.DeleteGroupToolTip", "Deletes the slot group and its slots.");
constexpr TextLiteral SetGroupText = Loc("AnimationSlots.Menu.SetGroup", "Set Slot Group to");
constexpr TextLiteral SetGroupToolTip =
    Loc("AnimationSlots.Menu.SetGroupToolTip", "Moves the slot to another slot group.");
constexpr TextLiteral RenameText = Loc("AnimationSlots.Menu.Rename", "Rename Slot");
constexpr TextLiteral RenameToolTip =
    Loc("AnimationSlots.Menu.RenameToolTip",
        "Renames the slot. If the skeleton is imported again, its source file adds the old name "
        "again.");
constexpr TextLiteral DeleteText = Loc("AnimationSlots.Menu.Delete", "Delete Slot");
constexpr TextLiteral DeleteToolTip = Loc("AnimationSlots.Menu.DeleteToolTip", "Deletes the slot.");
constexpr TextLiteral AddSlotText = Loc("AnimationSlots.Menu.AddSlot", "Add Slot");
constexpr TextLiteral AddSlotToolTip =
    Loc("AnimationSlots.Menu.AddSlotToolTip", "Adds a slot to this slot group.");
constexpr TextLiteral AddGroupText = Loc("AnimationSlots.Menu.AddGroup", "Add Group");
constexpr TextLiteral AddGroupToolTip =
    Loc("AnimationSlots.Menu.AddGroupToolTip", "Adds a slot group to the skeleton.");
constexpr TextLiteral NoNameText = Loc("AnimationSlots.Menu.NoName", "None");

constexpr TextLiteral SlotNameText = Loc("AnimationSlots.Name.Slot", "Slot Name");
constexpr TextLiteral GroupNameText = Loc("AnimationSlots.Name.Group", "Group Name");
constexpr TextLiteral QuestionTitle = Loc("AnimationSlots.Ask.Title", "Change Slots");

} // namespace animation_slot_manager_edit

bool AnimationSlotManagerPanel::CanEdit() const noexcept {
    // 물음은 하나씩이다. 답을 기다리는 동안에는 새 편집을 받지 않는다.
    return isStarted_ && !asked_.edit && edits_.CanEdit();
}

// ---- 명령 ----

Result<void> AnimationSlotManagerPanel::BuildCommands() noexcept {
    using Panel = AnimationSlotManagerPanel;
    const ui::CommandSet* const set =
        args_.shell != nullptr ? args_.shell->FindSet(GenericCommandSetName) : nullptr;
    if (set == nullptr) {
        Log::Warning(LogEditorAnimation,
                     "The Slot Manager has no {Set} command set; its keys are unavailable",
                     GenericCommandSetName);
        return Result<void>::Success();
    }

    auto list =
        SharedPtr<ui::CommandList>::TryMake(allocator_, allocator_, *set, args_.shell->Bindings());
    if (!list) {
        return Result<void>::Failure(list.Error());
    }

    auto mapped = list.Value()->Map(
        GenericRenameCommand, {.execute = Delegate<void()>::CreateRaw(this, &Panel::AskRename),
                               .canExecute = Delegate<bool()>::CreateRaw(this, &Panel::CanRename),
                               .describe = Delegate<Text()>::CreateLambda([]() noexcept {
                                   return Text(animation_slot_manager_edit::RenameToolTip);
                               })});
    mapped = mapped ? list.Value()->Map(
                          GenericDeleteCommand,
                          {.execute = Delegate<void()>::CreateRaw(this, &Panel::RemoveSelected),
                           .canExecute = Delegate<bool()>::CreateRaw(this, &Panel::CanRemove),
                           .describe = Delegate<Text()>::CreateRaw(this, &Panel::DescribeRemove)})
                    : Move(mapped);
    if (mapped) {
        commands_ = Move(list.Value());
    }

    return mapped;
}

Text AnimationSlotManagerPanel::DescribeRemove() const noexcept {
    using namespace animation_slot_manager_edit;
    const AnimationSlotTreeItem* const selected = isStarted_ ? tree_->Selected() : nullptr;
    return Text(selected != nullptr && selected->isGroup ? DeleteGroupToolTip : DeleteToolTip);
}

// ---- 메뉴 ----

void AnimationSlotManagerPanel::OpenMenu(Vec2 place, uint32 user) noexcept {
    naming_.Reset();
    if (auto opened = tree_->OpenPopup(place, user); !opened) {
        Log::Warning(LogEditorAnimation,
                     "The menu of the Slot Manager could not be opened: {Error}",
                     ErrorCodeName(opened.Error()));
    }
}

Result<SharedPtr<ui::Element>> AnimationSlotManagerPanel::MakePopup() noexcept {
    if (!isStarted_) {
        return Result<SharedPtr<ui::Element>>::Failure(ErrorCode::NotReady);
    }

    return naming_ ? MakeNamePopup() : MakeMenu();
}

Result<SharedPtr<ui::Element>> AnimationSlotManagerPanel::MakeMenu() noexcept {
    using namespace animation_slot_manager_edit;
    using Made = Result<SharedPtr<ui::Element>>;
    using Panel = AnimationSlotManagerPanel;
    auto context = ui::MenuContext::ForElement(allocator_, *tree_, shaper_, *tree_->Menu());
    if (!context) {
        return Made::Failure(context.Error());
    }

    ui::MenuBuilder menu(context.Value(), tree_->Menu());
    const AnimationSlotTreeItem* const selected = tree_->Selected();
    const auto add = [&](const TextLiteral& text, const TextLiteral& toolTip,
                         void (Panel::*run)() noexcept, bool (Panel::*canRun)() const noexcept) {
        menu.AddEntry(Text(text), {.execute = Delegate<void()>::CreateRaw(this, run),
                                   .canExecute = Delegate<bool()>::CreateRaw(this, canRun),
                                   .toolTip = Text(toolTip)});
    };
    // 셸의 명령이 있으면 단축키도 보인다.
    const auto addRemove = [&](const TextLiteral& text, const TextLiteral& toolTip) {
        if (commands_) {
            menu.AddCommand(GenericDeleteCommand, *commands_, ui::MenuCheckKind::None, {},
                            Text(text));
        } else {
            add(text, toolTip, &Panel::RemoveSelected, &Panel::CanRemove);
        }
    };
    if (selected != nullptr && selected->isGroup) {
        menu.BeginSection(Text(GroupHeading));
        addRemove(DeleteGroupText, DeleteGroupToolTip);
    } else if (selected != nullptr) {
        menu.BeginSection(Text(SlotHeading));
        menu.AddSubMenu(Text(SetGroupText),
                        ui::MenuFill::CreateLambda([this](ui::MenuBuilder& groups) noexcept {
                            FillGroups(groups);
                            return Result<void>::Success();
                        }),
                        {.canExecute = Delegate<bool()>::CreateLambda(
                             [this, canMove = !selected->name.IsNone()]() noexcept {
                                 return canMove && CanEdit();
                             }),
                         .toolTip = Text(SetGroupToolTip)});
        if (commands_) {
            menu.AddCommand(GenericRenameCommand, *commands_, ui::MenuCheckKind::None, {},
                            Text(RenameText));
        } else {
            add(RenameText, RenameToolTip, &Panel::AskRename, &Panel::CanRename);
        }

        addRemove(DeleteText, DeleteToolTip);
    }

    menu.BeginSection(Text(ManagerHeading));
    add(AddSlotText, AddSlotToolTip, &Panel::AskNewSlot, &Panel::CanEdit);
    add(AddGroupText, AddGroupToolTip, &Panel::AskNewGroup, &Panel::CanEdit);
    auto panel = menu.MakePanel();
    return panel ? Made::Success(SharedPtr<ui::Element>(panel.Value()))
                 : Made::Failure(panel.Error());
}

void AnimationSlotManagerPanel::FillGroups(ui::MenuBuilder& menu) noexcept {
    const AnimationSlotTreeItem* const selected = isStarted_ ? tree_->Selected() : nullptr;
    if (selected == nullptr || selected->isGroup) {
        return;
    }

    const Span<const AnimationSlotGroup> groups = edits_.Draft().Groups();
    for (uint32 group = 0; group < groups.Size(); ++group) {
        Text name = ReadNameText(*args_.packages, groups[group].name);
        menu.AddEntry(
            name.IsEmpty() ? Text(animation_slot_manager_edit::NoNameText) : Move(name),
            {.execute =
                 Delegate<void()>::CreateLambda([this, group]() noexcept { MoveSelected(group); }),
             .isChecked = Delegate<bool()>::CreateLambda(
                 [isCurrent = group == selected->place.group]() noexcept { return isCurrent; }),
             .check = ui::MenuCheckKind::Radio});
    }
}

// ---- 이름 칸 ----

void AnimationSlotManagerPanel::OpenName(const AnimationSlotEdit& edit) noexcept {
    const ui::Application* const application = ui::Application::Find(*this);
    if (application == nullptr) {
        return;
    }

    naming_ = edit;
    if (auto opened = tree_->OpenPopup(tree_->SelectedPlace(), application->LastInputUser());
        !opened) {
        naming_.Reset();
        Log::Warning(LogEditorAnimation,
                     "The name box of the Slot Manager could not be opened: {Error}",
                     ErrorCodeName(opened.Error()));
    }
}

void AnimationSlotManagerPanel::AskNewSlot() noexcept {
    if (!CanEdit()) {
        return;
    }

    SyncTree();
    AnimationSlotEdit edit{.kind = AnimationSlotEditKind::AddSlot};
    if (const AnimationSlotTreeItem* const selected = tree_->Selected()) {
        edit.targetPlace = selected->place.group;
        edit.target = selected->group;
    } else {
        // 초안에는 늘 DefaultGroup이 있다.
        const auto name =
            args_.packages->Registry().Names()->TryIntern(DefaultAnimationSlotGroupName);
        const Optional<uint32> group =
            name ? edits_.Draft().FindGroup(name.Value()) : Optional<uint32>();
        if (!group) {
            NotifyProblem(ErrorCode::NotFound);
            return;
        }

        edit.targetPlace = *group;
        edit.target = name.Value();
    }

    OpenName(edit);
}

void AnimationSlotManagerPanel::AskNewGroup() noexcept {
    if (CanEdit()) {
        SyncTree();
        OpenName({.kind = AnimationSlotEditKind::AddGroup});
    }
}

bool AnimationSlotManagerPanel::CanRename() const noexcept {
    const AnimationSlotTreeItem* const selected = CanEdit() ? tree_->Selected() : nullptr;
    return selected != nullptr && !selected->isGroup &&
           edits_.Draft().CanRenameSlot(selected->place.group, selected->place.slot);
}

void AnimationSlotManagerPanel::AskRename() noexcept {
    SyncTree();
    if (CanRename()) {
        const AnimationSlotTreeItem& slot = *tree_->Selected();
        OpenName(
            {.kind = AnimationSlotEditKind::RenameSlot, .place = slot.place, .item = slot.name});
    }
}

Result<SharedPtr<ui::Element>> AnimationSlotManagerPanel::MakeNamePopup() noexcept {
    using namespace animation_slot_manager_edit;
    using Made = Result<SharedPtr<ui::Element>>;
    auto popup =
        SharedPtr<ui::TextEntryPopup>::TryMake(allocator_, allocator_, shaper_, args_.platform);
    if (!popup) {
        return Made::Failure(popup.Error());
    }

    const bool isGroup = naming_->kind == AnimationSlotEditKind::AddGroup;
    const Text name = naming_->kind == AnimationSlotEditKind::RenameSlot
                          ? ReadNameText(*args_.packages, naming_->item)
                          : Text();
    auto ready = popup.Value()->Initialize(
        {.label = Text(isGroup ? GroupNameText : SlotNameText),
         .text = name.IsEmpty() ? StringView() : name.SourcePattern(),
         .fontSize = ui::NormalFontSize,
         .verify =
             ui::TextEntryPopup::Verifier::CreateRaw(this, &AnimationSlotManagerPanel::NameProblem),
         .onCommitted =
             Delegate<void(StringView)>::CreateRaw(this, &AnimationSlotManagerPanel::CommitName)});
    return ready ? Made::Success(SharedPtr<ui::Element>(popup.Value()))
                 : Made::Failure(ready.Error());
}

Result<AnimationSlotEdit> AnimationSlotManagerPanel::NamedEdit(StringView typed) const noexcept {
    const auto name = args_.packages->Registry().Names()->TryIntern(typed);
    if (!name) {
        return Result<AnimationSlotEdit>::Failure(name.Error() == ErrorCode::OutOfMemory
                                                      ? ErrorCode::OutOfMemory
                                                      : ErrorCode::InvalidArgument);
    }

    AnimationSlotEdit edit = *naming_;
    edit.name = name.Value();
    return Result<AnimationSlotEdit>::Success(edit);
}

bool AnimationSlotManagerPanel::KeepsName(StringView typed) const noexcept {
    // Name은 대소문자만 다른 것을 같다고 본다. 글로 견주어야 그대로인지 안다.
    return naming_->kind == AnimationSlotEditKind::RenameSlot &&
           ReadNameText(*args_.packages, naming_->item).SourcePattern() == typed;
}

Text AnimationSlotManagerPanel::NameProblem(StringView typed) noexcept {
    if (!isStarted_ || !naming_ || KeepsName(typed)) {
        return Text();
    }

    // 칸이 열린 동안 스켈레톤이 바뀌었을 수 있다. 지금 초안에 해 본다.
    (void)edits_.Revision();
    if (!edits_.CanEdit()) {
        return AnimationSlotEditProblem(ErrorCode::PermissionDenied);
    }

    const auto edit = NamedEdit(typed);
    AnimationSlotGroupDraft next(allocator_);
    auto done = edit ? next.CopyFrom(edits_.Draft()) : Result<void>::Failure(edit.Error());
    done = done ? edit.Value().Apply(next) : Move(done);
    return done ? Text() : AnimationSlotEditProblem(done.Error());
}

void AnimationSlotManagerPanel::CommitName(StringView typed) noexcept {
    if (!isStarted_ || !naming_) {
        return;
    }

    // 닫으면 상자가 사라져 글도 사라진다. 먼저 이름으로 바꾼다.
    const bool keepsName = KeepsName(typed);
    const auto edit = NamedEdit(typed);
    naming_.Reset();
    tree_->Menu()->Close();
    if (!edit) {
        NotifyProblem(edit.Error());
    } else if (!keepsName) {
        Request(edit.Value());
    }
}

// ---- 지우기와 옮기기 ----

bool AnimationSlotManagerPanel::CanRemove() const noexcept {
    const AnimationSlotTreeItem* const selected = CanEdit() ? tree_->Selected() : nullptr;
    if (selected == nullptr) {
        return false;
    }

    return selected->isGroup
               ? edits_.Draft().CanRemoveGroup(selected->place.group)
               : edits_.Draft().CanRemoveSlot(selected->place.group, selected->place.slot);
}

void AnimationSlotManagerPanel::RemoveSelected() noexcept {
    SyncTree();
    if (CanRemove()) {
        const AnimationSlotTreeItem item = *tree_->Selected();
        Request({.kind = item.isGroup ? AnimationSlotEditKind::RemoveGroup
                                      : AnimationSlotEditKind::RemoveSlot,
                 .place = item.place,
                 .item = item.name});
    }
}

void AnimationSlotManagerPanel::MoveSelected(uint32 group) noexcept {
    SyncTree();
    const AnimationSlotTreeItem* const selected = CanEdit() ? tree_->Selected() : nullptr;
    const Span<const AnimationSlotGroup> groups = edits_.Draft().Groups();
    if (selected != nullptr && !selected->isGroup && group < groups.Size()) {
        Request({.kind = AnimationSlotEditKind::MoveSlot,
                 .place = selected->place,
                 .item = selected->name,
                 .targetPlace = group,
                 .target = groups[group].name});
    }
}

// ---- 확인하고 묻기 ----

void AnimationSlotManagerPanel::Request(const AnimationSlotEdit& edit) noexcept {
    // 부른 쪽이 준 편집이 지울 것 안에 있을 수 있다.
    const AnimationSlotEdit wanted = edit;
    if (isStarted_ && !asked_.edit) {
        Decide(wanted, nullptr);
    }
}

void AnimationSlotManagerPanel::Decide(const AnimationSlotEdit& edit,
                                       const AnimationSlotUses* accepted) noexcept {
    AnimationSlotUses uses(allocator_);
    if (auto checked = edits_.Check(edit, uses); !checked) {
        NotifyProblem(checked.Error());
        return;
    }

    if (!uses.users.IsEmpty()) {
        ShowUsers(edit, uses);
        return;
    }

    Text question = AnimationSlotEditQuestion(*args_.packages, edit, uses, allocator_);
    if (question.IsEmpty() || (accepted != nullptr && AreSameAnimationSlotUses(*accepted, uses))) {
        Commit(edit);
        return;
    }

    asked_.edit = edit;
    asked_.uses = Move(uses);
    asked_.question = Move(question);
    asked_.waits = true;
}

void AnimationSlotManagerPanel::AskPending() noexcept {
    if (!asked_.waits) {
        return;
    }

    asked_.waits = false;
    // 물음은 Stop이 먼저 닫으므로 답이 이 객체보다 오래 살지 않는다.
    auto answer = EditorQuestion::Answer::CreateRaw(this, &AnimationSlotManagerPanel::OnAnswer);
    if (hook_.IsBound()) {
        hook_.Execute(asked_.question, Move(answer));
        return;
    }

    if (auto opened = question_.Open(*this, shaper_,
                                     {.title = Text(animation_slot_manager_edit::QuestionTitle),
                                      .message = asked_.question.Clone()},
                                     Move(answer));
        !opened) {
        Log::Error(LogEditorAnimation, "The question about the slots could not be shown: {Error}",
                   ErrorCodeName(opened.Error()));
        asked_.edit.Reset();
        NotifyProblem(opened.Error());
    }
}

void AnimationSlotManagerPanel::OnAnswer(ui::AppReturnType answer) noexcept {
    if (!isStarted_ || !asked_.edit) {
        return;
    }

    const AnimationSlotEdit edit = *asked_.edit;
    const AnimationSlotUses accepted = Move(asked_.uses);
    asked_.edit.Reset();
    asked_.uses = AnimationSlotUses(allocator_);
    if (answer == ui::AppReturnType::Yes) {
        // 답하는 동안 에셋이 바뀌었을 수 있다.
        Decide(edit, &accepted);
    }
}

void AnimationSlotManagerPanel::CancelQuestion() noexcept {
    question_.Cancel();
    asked_.edit.Reset();
    asked_.waits = false;
}

void AnimationSlotManagerPanel::Commit(const AnimationSlotEdit& edit) noexcept {
    if (auto done = edits_.Edit(edit); !done) {
        NotifyProblem(done.Error());
        return;
    }

    if (blocked_ && blocked_->kind == edit.kind && blocked_->item == edit.item) {
        CloseUsers();
    }

    switch (edit.kind) {
    case AnimationSlotEditKind::AddGroup:
        ShowItem(edit.name, true);
        break;
    case AnimationSlotEditKind::AddSlot:
    case AnimationSlotEditKind::RenameSlot:
        ShowItem(edit.name, false);
        break;
    case AnimationSlotEditKind::MoveSlot:
        ShowItem(edit.item, false);
        break;
    case AnimationSlotEditKind::RemoveSlot:
    case AnimationSlotEditKind::RemoveGroup:
        SyncTree();
        break;
    }

    // SyncTree가 번호를 맞췄으므로 다음 Update는 보지 않는다.
    CheckBlocked();
}

} // namespace rocks::editor
