#include "SkeletonTree.h"

#include "../EditorMeshLog.h"
#include "SkeletonBlendHeader.h"
#include "SkeletonBonePicker.h"
#include "SkeletonBoneReduction.h"
#include "SkeletonCommands.h"
#include "SkeletonEditing.h"
#include "SkeletonModel.h"
#include "SkeletonRetargetTexts.h"
#include "SkeletonSelection.h"
#include "SkeletonSocketDragOperation.h"
#include "SkeletonState.h"
#include "SkeletonTreeRow.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <EditorMesh/MeshEditorIds.h>
#include <Localization/Loc.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <UiCore/DragEvent.h>
#include <UiCore/KeyEvent.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Text/TextShaper.h>

// Skeleton 트리의 편집 부분이다(Docs/Design/MeshEditor 17.7절): 문맥 메뉴, 키, 이름 바꾸기, 끌어
// 놓기.
namespace rocks::editor {

namespace skeleton_tree_edit_file {

namespace {

constexpr TextLiteral ItemActionsHeading =
    Loc("SkeletonTree.ItemActionsHeading", "Selected Item Actions");
constexpr TextLiteral BoneActionsHeading =
    Loc("SkeletonTree.BoneActionsHeading", "Selected Bone Actions");
constexpr TextLiteral RetargetHeading =
    Loc("SkeletonTree.RetargetHeading", "Bone Translation Retargeting");
constexpr TextLiteral BoneReductionHeading =
    Loc("SkeletonTree.BoneReductionHeading", "LOD Bone Reduction");
constexpr TextLiteral RemoveSelectedText =
    Loc("SkeletonTree.RemoveSelectedBones", "Remove Selected...");
constexpr TextLiteral RemoveChildrenText =
    Loc("SkeletonTree.RemoveChildBones", "Remove Children...");
constexpr TextLiteral RemoveUnusedText = Loc("SkeletonTree.RemoveUnusedBones", "Remove All Unused");
constexpr TextLiteral RemoveUnusedToolTip =
    Loc("SkeletonTree.RemoveUnusedBonesToolTip",
        "Remove all bones that have no vertices weighted against them from LOD 0 and below. Parent "
        "bones, and parents of parents of needed bones will be kept.");
constexpr TextLiteral FromLodAndBelowText =
    Loc("SkeletonTree.FromLodAndBelow", "From LOD {Lod} and below");
constexpr TextLiteral FromLodOnlyText = Loc("SkeletonTree.FromLodOnly", "From LOD {Lod} only");
constexpr TextLiteral SelectedFromLodAndBelowToolTip =
    Loc("SkeletonTree.SelectedFromLodAndBelowToolTip",
        "Remove selected bones from current LOD {Lod} and all lower LODs");
constexpr TextLiteral SelectedFromLodOnlyToolTip = Loc(
    "SkeletonTree.SelectedFromLodOnlyToolTip", "Remove selected bones from current LOD {Lod} only");
constexpr TextLiteral ChildrenFromLodAndBelowToolTip =
    Loc("SkeletonTree.ChildrenFromLodAndBelowToolTip",
        "Remove children of the selected bones from current LOD {Lod} and all lower LODs");
constexpr TextLiteral ChildrenFromLodOnlyToolTip =
    Loc("SkeletonTree.ChildrenFromLodOnlyToolTip",
        "Remove children of the selected bones from current LOD {Lod} only");
constexpr TextLiteral VirtualBoneActionsHeading =
    Loc("SkeletonTree.VirtualBoneActionsHeading", "Selected Virtual Bone Actions");
constexpr TextLiteral RenameVirtualBoneText =
    Loc("SkeletonTree.RenameVirtualBone", "Rename Virtual Bone");
constexpr TextLiteral AddVirtualBoneText = Loc("SkeletonTree.AddVirtualBone", "Add Virtual Bone");
constexpr TextLiteral AddVirtualBoneToolTip =
    Loc("SkeletonTree.AddVirtualBoneToolTip", "Adds a virtual bone to the skeleton.");
constexpr TextLiteral PickTargetText = Loc("SkeletonTree.PickTargetBone", "Pick Target Bone...");
constexpr TextLiteral SocketActionsHeading =
    Loc("SkeletonTree.SocketActionsHeading", "Selected Socket Actions");
constexpr TextLiteral CopyBoneNamesText = Loc("SkeletonTree.CopyBoneNames", "Copy Bone Names");
constexpr TextLiteral CopyBoneNamesToolTip =
    Loc("SkeletonTree.CopyBoneNamesToolTip", "Copy selected bone names to clipboard");

constexpr StringView CopiedNameSeparator = "\r\n";

void WarnTree(const Result<void>& result, StringView action) noexcept {
    if (!result) {
        Log::Warning(LogEditorMesh, "The skeleton tree could not {Action}: {Error}", action,
                     ErrorCodeName(result.Error()));
    }
}

} // namespace

} // namespace skeleton_tree_edit_file

using namespace skeleton_tree_edit_file;

// ---- 문맥 메뉴 ----

Result<void> SkeletonTree::BuildContextMenu() noexcept {
    auto menu = ui::MenuAnchor::MakeContextAnchor(allocator_);
    if (!menu) {
        return Result<void>::Failure(menu.Error());
    }

    menu.Value()->SetMenuFactory(
        ui::MenuAnchor::MenuFactory::CreateRaw(this, &SkeletonTree::MakeContextMenu));
    if (auto added = TryAddChild(menu.Value()); !added) {
        return added;
    }

    contextMenu_ = Move(menu.Value());
    return Result<void>::Success();
}

Result<SharedPtr<ui::Element>> SkeletonTree::MakeContextMenu() noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    auto context = ui::MenuContext::ForElement(allocator_, *this, args_.shaper, *contextMenu_);
    if (!context) {
        return ElementResult::Failure(context.Error());
    }

    usize joints = 0;
    usize virtualBones = 0;
    usize sockets = 0;
    for (const SkeletonItemRef& picked : State().Selection().Items()) {
        ++(picked.IsSocket() ? sockets : joints);
        virtualBones += picked.kind == SkeletonItemKind::VirtualBone ? 1 : 0;
    }

    // 묶음과 항목의 차례와 있음은 UE와 같다(17.7절 7, 17.9절 MX9e2 5).
    ui::MenuBuilder menu(context.Value(), contextMenu_.Get());
    const SkeletonCommands& commands = *args_.commands;
    if (sockets != 0 || virtualBones != 0) {
        menu.BeginSection(Text(ItemActionsHeading));
        commands.AddTo(menu, GenericDeleteCommand);
    }

    if (joints != 0) {
        menu.BeginSection(Text(BoneActionsHeading));
        menu.AddEntry(Text(CopyBoneNamesText),
                      {.execute = Delegate<void()>::CreateRaw(this, &SkeletonTree::CopyBoneNames),
                       .canExecute = Delegate<bool()>::CreateLambda(
                           [this]() noexcept { return CanCopyBoneNames(); }),
                       .toolTip = Text(CopyBoneNamesToolTip)});
        if (joints != virtualBones) {
            commands.AddTo(menu, SkeletalMeshResetBoneTransformsCommand);
        }

        if (joints == 1) {
            commands.AddTo(menu, SkeletalMeshAddSocketCommand);
            commands.AddTo(menu, GenericPasteCommand);
            commands.AddTo(menu, SkeletalMeshPasteSocketsToBoneCommand);
        }

        AddVirtualBoneMenu(menu, contextMenu_);
    }

    AddRecursiveBlend(menu);
    if (joints != virtualBones && IsRetargetingShown()) {
        AddRetargetMenu(menu);
    }

    if (joints != virtualBones && args_.reduction) {
        AddBoneReductionMenu(menu);
    }

    if (virtualBones == 1) {
        menu.BeginSection(Text(VirtualBoneActionsHeading));
        commands.AddTo(menu, GenericRenameCommand, Text(RenameVirtualBoneText));
    }

    if (sockets != 0) {
        menu.BeginSection(Text(SocketActionsHeading));
        commands.AddTo(menu, GenericCopyCommand);
        if (sockets == 1) {
            commands.AddTo(menu, GenericRenameCommand);
            AddSocketPlaceCommand(menu);
        }
    }

    if (joints == 0 && sockets == 0) {
        commands.AddTo(menu, GenericPasteCommand);
    }

    auto panel = menu.MakePanel();
    return panel ? ElementResult::Success(panel.Value()) : ElementResult::Failure(panel.Error());
}

void SkeletonTree::AddVirtualBoneMenu(ui::MenuBuilder& menu,
                                      const SharedPtr<ui::MenuAnchor>& anchor) noexcept {
    menu.AddSubMenu(Text(AddVirtualBoneText),
                    ui::MenuFill::CreateLambda([this, weak = WeakPtr<ui::MenuAnchor>(anchor)](
                                                   ui::MenuBuilder& sub) noexcept {
                        return FillVirtualBoneMenu(sub, weak);
                    }),
                    {.canExecute = Delegate<bool()>::CreateLambda(
                         [this]() noexcept { return Editing().CanAddVirtualBones(); }),
                     .toolTip = Text(AddVirtualBoneToolTip)});
}

Result<void> SkeletonTree::FillVirtualBoneMenu(ui::MenuBuilder& menu,
                                               const WeakPtr<ui::MenuAnchor>& anchor) noexcept {
    auto picker = SharedPtr<SkeletonBonePicker>::TryMake(allocator_, allocator_);
    if (!picker) {
        return Result<void>::Failure(picker.Error());
    }

    auto ready = picker.Value()->Initialize(
        {.state = args_.state,
         .shaper = args_.shaper,
         .platform = args_.platform,
         .title = Text(PickTargetText),
         .onPicked = Delegate<void(Name)>::CreateLambda([this, anchor](Name target) noexcept {
             // 편집의 알림이 창을 닫을 수 있어 편집을 쥔다.
             const SharedPtr<SkeletonEditing> editing = args_.editing;
             if (const SharedPtr<ui::MenuAnchor> open = anchor.Lock()) {
                 open->Close();
             }

             // 실패는 편집이 알린다.
             (void)editing->AddVirtualBones(target);
         })});
    if (ready) {
        menu.AddWidget(Text(), picker.Value());
    }

    return ready;
}

void SkeletonTree::AddRetargetMenu(ui::MenuBuilder& menu) noexcept {
    menu.BeginSection(Text(RetargetHeading));
    // UE의 차례다.
    for (const BoneTranslationRetarget mode :
         {BoneTranslationRetarget::Skeleton, BoneTranslationRetarget::Animation,
          BoneTranslationRetarget::AnimationScaled, BoneTranslationRetarget::AnimationRelative,
          BoneTranslationRetarget::OrientAndScale}) {
        menu.AddEntry(Text(RecursiveRetargetText(mode)),
                      {.execute = Delegate<void()>::CreateLambda([this, mode]() noexcept {
                           // 편집의 알림이 창을 닫을 수 있어 편집을 쥔다. 실패는 편집이 알린다.
                           const SharedPtr<SkeletonEditing> editing = args_.editing;
                           (void)editing->SetRetargetModeRecursive(mode);
                       }),
                       .canExecute = Delegate<bool()>::CreateLambda(
                           [this]() noexcept { return Editing().CanSetRetargetModeRecursive(); }),
                       .toolTip = Text(RetargetModeToolTip(mode))});
    }
}

void SkeletonTree::AddBoneReductionMenu(ui::MenuBuilder& menu) noexcept {
    menu.BeginSection(Text(BoneReductionHeading));
    AddBoneReductionSubMenu(menu, BoneReductionTarget::Selected);
    AddBoneReductionSubMenu(menu, BoneReductionTarget::Children);
    menu.AddSeparator();
    menu.AddEntry(Text(RemoveUnusedText),
                  {.execute = Delegate<void()>::CreateLambda([this]() noexcept {
                       // 편집의 알림이 창을 닫을 수 있어 쥔다. 실패는 스스로 알린다.
                       const SharedPtr<SkeletonBoneReduction> reduction = args_.reduction;
                       (void)reduction->RemoveUnused();
                   }),
                   .canExecute = Delegate<bool()>::CreateLambda(
                       [this]() noexcept { return args_.reduction->CanEdit(); }),
                   .toolTip = Text(RemoveUnusedToolTip)});
}

void SkeletonTree::AddBoneReductionSubMenu(ui::MenuBuilder& menu,
                                           BoneReductionTarget target) noexcept {
    // 메뉴가 열린 동안 미리보기의 LOD가 바뀌어도 글에 적힌 LOD에 쓴다.
    const uint32 lod = args_.reduction->ShownLod();
    const bool selected = target == BoneReductionTarget::Selected;
    menu.AddSubMenu(
        Text(selected ? RemoveSelectedText : RemoveChildrenText),
        ui::MenuFill::CreateLambda([this, target, selected, lod](ui::MenuBuilder& sub) noexcept {
            const auto add = [&](const TextLiteral& label, const TextLiteral& toolTip,
                                 bool andBelow) noexcept {
                sub.AddEntry(
                    Text::Format(label, {{"Lod", lod}}),
                    {.execute =
                         Delegate<void()>::CreateLambda([this, target, lod, andBelow]() noexcept {
                             const SharedPtr<SkeletonBoneReduction> reduction = args_.reduction;
                             (void)reduction->Remove(target, lod, andBelow);
                         }),
                     .canExecute = Delegate<bool()>::CreateLambda(
                         [this, target]() noexcept { return args_.reduction->CanRemove(target); }),
                     .toolTip = Text::Format(toolTip, {{"Lod", lod}})});
            };
            add(FromLodAndBelowText,
                selected ? SelectedFromLodAndBelowToolTip : ChildrenFromLodAndBelowToolTip, true);
            add(FromLodOnlyText, selected ? SelectedFromLodOnlyToolTip : ChildrenFromLodOnlyToolTip,
                false);
            return Result<void>::Success();
        }),
        {.canExecute = Delegate<bool()>::CreateLambda(
             [this, target]() noexcept { return args_.reduction->CanRemove(target); })});
}

void SkeletonTree::SetRetargetMode(Name bone, BoneTranslationRetarget mode) noexcept {
    const SharedPtr<SkeletonEditing> editing = args_.editing;
    (void)editing->SetRetargetMode(bone, mode);
}

void SkeletonTree::AddSocketPlaceCommand(ui::MenuBuilder& menu) const noexcept {
    for (const SkeletonItemRef& picked : State().Selection().Items()) {
        const uint32 item = State().Model().Find(picked);
        if (!picked.IsSocket() || item == NoSkeletonItem) {
            continue;
        }

        const bool shared = State().Model().Items()[item].shared;
        if (picked.kind == SkeletonItemKind::MeshSocket) {
            args_.commands->AddTo(menu, shared ? SkeletalMeshRemoveMeshSocketCommand
                                               : SkeletalMeshPromoteSocketCommand);
        } else if (!shared) {
            args_.commands->AddTo(menu, SkeletalMeshCreateMeshSocketCommand);
        }
    }
}

bool SkeletonTree::CanCopyBoneNames() const noexcept {
    for (const SkeletonItemRef& picked : State().Selection().Items()) {
        if (!picked.IsSocket()) {
            return args_.platform.writeClipboardText != nullptr;
        }
    }

    return false;
}

void SkeletonTree::CopyBoneNames() noexcept {
    if (!CanCopyBoneNames()) {
        return;
    }

    String names(allocator_);
    Result<void> written = Result<void>::Success();
    for (const SkeletonItemRef& picked : State().Selection().Items()) {
        const uint32 item = State().Model().Find(picked);
        if (picked.IsSocket() || item == NoSkeletonItem) {
            continue;
        }

        if (written && !names.IsEmpty()) {
            written = names.TryAppend(CopiedNameSeparator);
        }

        if (written) {
            written = names.TryAppend(State().Model().TextOf(item));
        }
    }

    if (written) {
        written = args_.platform.writeClipboardText(names.View());
    }

    WarnTree(written, "copy the bone names");
}

ui::PointerReply SkeletonTree::OnPointerEvent(const ui::PointerEvent& event) noexcept {
    if (!contextMenu_ || event.source != ui::PointerSource::Mouse ||
        event.button != input::MouseButton::Right ||
        (event.type != ui::PointerEventType::Down && event.type != ui::PointerEventType::Up)) {
        return Element::OnPointerEvent(event);
    }

    if (event.type == ui::PointerEventType::Down) {
        return {.handled = true};
    }

    // 고르지 않은 행이면 그것만 고른다. 고른 행이면 여럿을 그대로 둔다.
    for (usize index = 0; index < tree_->RowCount(); ++index) {
        const auto* row = ui::ElementCast<SkeletonTreeRow>(tree_->ChildAt(index));
        if (row == nullptr || !row->GetGeometry().Contains(event.position)) {
            continue;
        }

        const uint32 item = keys_.ItemOf(row->Item().key);
        if (item == NoSkeletonItem) {
            break;
        }

        const SkeletonItemRef hit = State().Model().Items()[item].ref;
        if (!State().Selection().IsSelected(hit)) {
            WarnTree(State().Selection().SelectOne(hit), "select the item under the pointer");
        }

        break;
    }

    ui::AffineTransform2D inverse;
    if (GetGeometry().render.TryInverse(inverse)) {
        WarnTree(contextMenu_->OpenAt(inverse.Apply(event.position), event.userId,
                                      ui::FocusCause::Pointer),
                 "open its menu");
    }

    return {.handled = true};
}

ui::KeyReply SkeletonTree::OnKeyEvent(const ui::KeyEvent& key) noexcept {
    // 이름이나 값을 치는 동안의 키는 글의 것이다.
    if (!IsEditingName() && !IsTypingBlend() && args_.commands->ProcessKey(key)) {
        return ui::KeyReply::Handled();
    }

    return Element::OnKeyEvent(key);
}

// ---- 이름 바꾸기 ----

void SkeletonTree::BeginRename(const SkeletonItemRef& renamed, uint32 user) noexcept {
    if (!tree_ || !renamed.IsRenamable() || !Editing().CanEdit(renamed.kind)) {
        return;
    }

    const SkeletonItemRef target = renamed;
    const uint32 item = State().Model().Find(target);
    if (item != NoSkeletonItem && !filter_.IsVisible(item) && IsSearching()) {
        ClearSearch();
    }

    if (!filter_.IsVisible(item)) {
        Log::Warning(LogEditorMesh,
                     "An item is hidden by the filters of the skeleton tree and cannot be renamed");
        return;
    }

    RevealItem(item);
    renaming_ = target;
    rename_.Begin(tree_, item, user);
}

bool SkeletonTree::IsEditingName() const noexcept {
    if (blendHeader_ && blendHeader_->IsEditing()) {
        return true;
    }

    for (usize index = 0; tree_ && index < tree_->RowCount(); ++index) {
        const auto* row = ui::ElementCast<SkeletonTreeRow>(tree_->ChildAt(index));
        if (row != nullptr && row->Editor() != nullptr && row->Editor()->IsInEditMode()) {
            return true;
        }
    }

    return false;
}

void SkeletonTree::CancelEditing() noexcept {
    blendHeader_->Cancel();
    for (usize index = 0; index < tree_->RowCount(); ++index) {
        if (auto* row = ui::ElementCast<SkeletonTreeRow>(tree_->ChildAt(index)); row != nullptr) {
            row->CancelEditing();
        }
    }
}

void SkeletonTree::HandleDoubleClicked(uint64 key) noexcept {
    const uint32 item = keys_.ItemOf(key);
    if (item == NoSkeletonItem) {
        return;
    }

    const ui::Application* const application = ui::Application::Find(*this);
    BeginRename(State().Model().Items()[item].ref,
                application != nullptr ? application->LastInputUser() : 0);
}

void SkeletonTree::HandleEditPicked() noexcept {
    if (!IsSearching()) {
        return;
    }

    for (const SkeletonItemRef& picked : State().Selection().Items()) {
        const uint32 item = State().Model().Find(picked);
        // 소켓 거르기에 걸러진 것은 찾는 글을 비워도 보이지 않는다.
        if (item != NoSkeletonItem && !filter_.IsVisible(item) &&
            (!picked.IsSocket() ||
             PassesSocketFilter(State().Model().Items()[item], State().SocketFilter()))) {
            ClearSearch();
            RevealPicked();
            ShowPicked();
            return;
        }
    }
}

void SkeletonTree::ClearSearch() noexcept {
    if (args_.clearSearch.IsBound()) {
        args_.clearSearch.Execute();
    } else {
        WarnTree(SetSearchText({}), "clear its search text");
    }
}

// ---- 끌어 놓기 ----

ui::PointerReply SkeletonTree::BeginDrag(uint64 key) noexcept {
    const uint32 item = keys_.ItemOf(key);
    if (item == NoSkeletonItem) {
        return {};
    }

    const SkeletonItemRef socket = State().Model().Items()[item].ref;
    if (!socket.IsSocket() || !Editing().CanEdit(socket.kind)) {
        return {};
    }

    auto operation = SharedPtr<SkeletonSocketDragOperation>::TryMake(
        allocator_, args_.shaper, args_.state, socket,
        Text::FromValue(State().Model().TextOf(item)));
    if (!operation) {
        WarnTree(Result<void>::Failure(operation.Error()), "start a socket drag");
        return {};
    }

    return ui::PointerReply{.handled = true, .beginDrag = operation.Value()};
}

ui::DragOverReply SkeletonTree::DragOverRow(uint64 key, const ui::DragEvent& event) noexcept {
    auto* const drag = ui::DragOperationCast<SkeletonSocketDragOperation>(event.operation.Get());
    if (drag == nullptr || &drag->State() != args_.state.Get()) {
        return ui::DragOverReply::Unhandled;
    }

    const uint32 item = keys_.ItemOf(key);
    const bool allowed =
        item != NoSkeletonItem &&
        Editing().CanDrop(drag->Socket(), State().Model().Items()[item].ref, event.modifiers.alt);
    const ui::DragOverReply reply = allowed ? ui::DragOverReply::Accept : ui::DragOverReply::Reject;
    drag->SetVerdict(reply);
    return reply;
}

bool SkeletonTree::DropOnRow(uint64 key, const ui::DragEvent& event) noexcept {
    auto* const drag = ui::DragOperationCast<SkeletonSocketDragOperation>(event.operation.Get());
    // 놓는 순간의 수정키로 다시 판정한다.
    const ui::DragOverReply reply = DragOverRow(key, event);
    if (reply != ui::DragOverReply::Accept) {
        // 거절한 끌기도 여기서 끝난다.
        return reply == ui::DragOverReply::Reject;
    }

    const SkeletonItemRef socket = drag->Socket();
    const SkeletonItemRef bone = State().Model().Items()[keys_.ItemOf(key)].ref;
    // 실패는 편집이 알린다.
    if (event.modifiers.alt) {
        (void)Editing().DuplicateTo(socket, bone);
    } else if (Editing().Reparent(socket, bone, event.modifiers.shift)) {
        // 접힌 본에 놓아도 옮긴 것이 보이게 한다.
        RevealItem(State().Model().Find(socket));
        ShowPicked();
    }

    return true;
}

void SkeletonTree::LeaveRow(const ui::DragEvent& event) noexcept {
    if (auto* const drag =
            ui::DragOperationCast<SkeletonSocketDragOperation>(event.operation.Get())) {
        drag->SetVerdict(ui::DragOverReply::Unhandled);
    }
}

} // namespace rocks::editor
