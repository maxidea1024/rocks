#include "SkeletonTreeRow.h"

#include "../EditorMeshLog.h"
#include "SkeletonBlendCell.h"
#include "SkeletonEditing.h"
#include "SkeletonRetargetCell.h"
#include "SkeletonState.h"
#include "SkeletonTree.h"
#include "SkeletonViewOptions.h"
#include "SkeletonVirtualBones.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
#include <SkeletonView/SkeletonBlendProfiles.h>
#include <SkeletonView/SkeletonModel.h>
#include <SkeletonView/SkeletonNameHighlight.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <UiCore/DragEvent.h>
#include <UiCore/Style.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace skeleton_tree_row_file {

namespace {

constexpr TextLiteral SocketToolTip =
    Loc("SkeletonTree.Socket.ToolTip",
        "{Socket}\n\nHold Alt to duplicate the socket.\nHold Shift to keep the same absolute "
        "location on the new parent bone.");

} // namespace

} // namespace skeleton_tree_row_file

using namespace skeleton_tree_row_file;

SkeletonTreeRow::SkeletonTreeRow(Allocator& allocator, SkeletonTree& tree) noexcept
    : SkeletonTreeRowView(allocator, tree), allocator_(allocator), tree_(tree),
      shownName_(allocator) {
}

SkeletonTreeRow::~SkeletonTreeRow() noexcept = default;

Result<void> SkeletonTreeRow::Initialize() noexcept {
    if (auto ready = SkeletonTreeRowView::Initialize(); !ready) {
        return ready;
    }

    auto prefix = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    if (!prefix) {
        return Result<void>::Failure(prefix.Error());
    }

    auto editor = MakeEditor();
    if (!editor) {
        return Result<void>::Failure(editor.Error());
    }

    auto retargeting = SharedPtr<SkeletonRetargetCell>::TryMake(allocator_, allocator_);
    if (!retargeting) {
        return Result<void>::Failure(retargeting.Error());
    }

    auto blend = SharedPtr<SkeletonBlendCell>::TryMake(allocator_, allocator_);
    if (!blend) {
        return Result<void>::Failure(blend.Error());
    }

    Result<void> ready = retargeting.Value()->Initialize(
        {.shaper = tree_.Shaper(),
         .onPicked = Delegate<void(rocks::Name, BoneTranslationRetarget)>::CreateRaw(
             &tree_, &SkeletonTree::SetRetargetMode)});
    if (ready) {
        ready =
            blend.Value()->Initialize({.shaper = tree_.Shaper(),
                                       .platform = tree_.PlatformServices(),
                                       .onCommitted = SkeletonBlendCell::CommitHandler::CreateRaw(
                                           &tree_, &SkeletonTree::SetBlendScale)});
    }

    ready = ready ? TryAddChild(prefix.Value()) : Move(ready);
    ready = ready ? TryAddChild(editor.Value()) : Move(ready);
    ready = ready ? TryAddChild(retargeting.Value()) : Move(ready);
    ready = ready ? TryAddChild(blend.Value()) : Move(ready);
    if (!ready) {
        return ready;
    }

    prefix_ = Move(prefix.Value());
    prefix_->SetVisibility(ui::Visibility::Collapsed);
    editor_ = Move(editor.Value());
    editor_->SetVisibility(ui::Visibility::Collapsed);
    editor_->SetClipping(ui::ElementClipping::OnDemand);
    retargeting_ = Move(retargeting.Value());
    retargeting_->SetVisibility(ui::Visibility::Collapsed);
    blend_ = Move(blend.Value());
    blend_->SetVisibility(ui::Visibility::Collapsed);
    return Result<void>::Success();
}

Result<SharedPtr<ui::InlineEditableText>> SkeletonTreeRow::MakeEditor() noexcept {
    using EditorResult = Result<SharedPtr<ui::InlineEditableText>>;
    auto editor = SharedPtr<ui::InlineEditableText>::TryMake(allocator_, allocator_, tree_.Shaper(),
                                                             tree_.PlatformServices());
    if (!editor) {
        return EditorResult::Failure(editor.Error());
    }

    // 여럿을 골랐을 때 다시 누르는 것은 하나로 좁히는 것이지 이름 바꾸기가 아니다.
    auto ready = editor.Value()->Initialize(
        {.fontSize = ui::NormalFontSize,
         .isSelected = Delegate<bool()>::CreateLambda([this]() noexcept {
             const Optional<SkeletonItemRef> target = tree_.Editing().RenameTarget();
             return target.HasValue() && target.Value() == Ref();
         }),
         .onVerifyTextChanged = Delegate<bool(StringView, Text&)>::CreateLambda(
             [this](StringView text, Text& error) noexcept {
                 return tree_.Editing().ValidateName(Ref(), text, error);
             }),
         .onTextCommitted = Delegate<void(StringView, ui::TextCommitReason)>::CreateLambda(
             [this](StringView text, ui::TextCommitReason reason) noexcept {
                 HandleCommitted(text, reason == ui::TextCommitReason::Cleared);
             })});
    return ready ? Move(editor) : EditorResult::Failure(ready.Error());
}

void SkeletonTreeRow::HandleCommitted(StringView text, bool cancelled) noexcept {
    if (Item().key == 0) {
        return;
    }

    // 취소는 원래 글로 온다.
    if (!cancelled && text != shownName_.View()) {
        // 실패는 편집이 알린다.
        const SkeletonItemRef renamed = Ref();
        (void)tree_.Editing().Rename(renamed, text);
    }

    if (!tree_.List()->IsRefreshPending()) {
        // 거절된 글을 되돌린다. 실패는 Bind가 Warning으로 남긴다.
        (void)Bind(Item());
    }
}

void SkeletonTreeRow::CancelEditing() noexcept {
    if (editor_) {
        editor_->CancelPendingEnter();
        editor_->CancelEditMode();
    }
}

void SkeletonTreeRow::CancelBlend() noexcept {
    if (blend_) {
        blend_->CancelEditing();
    }
}

void SkeletonTreeRow::OnItemChanging() noexcept {
    CancelEditing();
    hint_.Reset(*this);
}

Text SkeletonTreeRow::ToolTipOf(const SkeletonItem& entry) const noexcept {
    Text text = SkeletonTreeRowView::ToolTipOf(entry);
    return entry.ref.IsSocket() ? SocketToolTip.Format({{"Socket", text}}) : Move(text);
}

Result<void> SkeletonTreeRow::BindName(uint32 item) noexcept {
    const SkeletonModel& model = tree_.State().Model();
    const SkeletonItem& entry = model.Items()[item];
    const bool renamable = entry.ref.IsRenamable();
    editor_->SetVisibility(renamable ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    ShowTitle(!renamable);
    prefix_->SetVisibility(entry.ref.kind == SkeletonItemKind::VirtualBone
                               ? ui::Visibility::HitTestInvisible
                               : ui::Visibility::Collapsed);
    if (!renamable) {
        return SkeletonTreeRowView::BindName(item);
    }

    const ui::ColorRef color = TitleColorOf(item);
    editor_->Label()->SetColor(color);
    prefix_->SetColor(color);
    return BindEditor(model.TextOf(item));
}

Result<void> SkeletonTreeRow::BindEditor(StringView name) noexcept {
    editor_->SetReadOnly(!tree_.Editing().CanEdit(Ref().kind));
    if (editor_->IsInEditMode()) {
        return Result<void>::Success();
    }

    const VirtualBoneNameParts parts = Ref().kind == SkeletonItemKind::VirtualBone
                                           ? SplitVirtualBoneName(name)
                                           : VirtualBoneNameParts{.prefix = {}, .rest = name};
    auto bound = shownName_.TryAssign(parts.rest);
    if (bound) {
        bound = editor_->SetText(parts.rest);
    }

    if (bound) {
        bound = HighlightSkeletonName(allocator_, *editor_->Label(), name, parts.rest,
                                      tree_.SearchText());
    }

    if (!bound || parts.prefix.IsEmpty()) {
        prefix_->SetVisibility(ui::Visibility::Collapsed);
        return bound;
    }

    bound = prefix_->BindText(Text::FromValue(parts.prefix), tree_.Shaper(),
                              {.size = ui::NormalFontSize});
    return bound
               ? HighlightSkeletonName(allocator_, *prefix_, name, parts.prefix, tree_.SearchText())
               : Move(bound);
}

Result<void> SkeletonTreeRow::BindCells(uint32 item) noexcept {
    auto bound = BindRetargeting(item);
    return bound ? BindBlend(tree_.State().Model().Items()[item]) : Move(bound);
}

Result<void> SkeletonTreeRow::BindRetargeting(uint32 item) noexcept {
    const SkeletonItem& entry = tree_.State().Model().Items()[item];
    hasRetargeting_ = entry.retargetMode.HasValue();
    SyncColumns();
    if (!hasRetargeting_) {
        retargeting_->Reset();
        return Result<void>::Success();
    }

    return retargeting_->Bind({.bone = entry.ref.name,
                               .mode = entry.retargetMode.Value(),
                               .color = TitleColorOf(item),
                               .enabled = tree_.Editing().CanEdit(entry.ref.kind)});
}

Result<void> SkeletonTreeRow::BindBlend(const SkeletonItem& entry) noexcept {
    const BoneBlendProfile* const profile = tree_.PickedBlendProfile();
    const bool joint = entry.ref.kind == SkeletonItemKind::VirtualBone ||
                       (entry.ref.kind == SkeletonItemKind::Bone &&
                        tree_.State().Model().HasSkeleton() && entry.number != NoSkeletonItem);
    hasBlend_ = profile != nullptr && joint;
    // 접히면 고치던 값이 앞의 본에 확정된다.
    SyncColumns();
    return hasBlend_ ? blend_->Bind({.profile = profile->name,
                                     .joint = entry.ref,
                                     .scale = BlendScaleOf(*profile, entry.ref.name),
                                     .mode = profile->mode,
                                     .enabled = tree_.Editing().CanEdit(SkeletonItemKind::Bone)})
                     : Result<void>::Success();
}

void SkeletonTreeRow::SyncBlendProfile() noexcept {
    const uint32 item = tree_.Keys().ItemOf(Item().key);
    if (!blend_ || item == NoSkeletonItem) {
        return;
    }

    if (auto bound = BindBlend(tree_.State().Model().Items()[item]); !bound) {
        Log::Warning(LogEditorMesh, "Skeleton tree row {Item} could not be shown: {Error}", item,
                     ErrorCodeName(bound.Error()));
    }

    InvalidateLayout();
}

void SkeletonTreeRow::SyncColumns() noexcept {
    if (!retargeting_) {
        return;
    }

    retargeting_->SetVisibility(hasRetargeting_ && tree_.IsRetargetingShown()
                                    ? ui::Visibility::Visible
                                    : ui::Visibility::Collapsed);
    blend_->SetVisibility(hasBlend_ && tree_.IsBlendColumnShown() ? ui::Visibility::Visible
                                                                  : ui::Visibility::Collapsed);
    InvalidateArrangement();
}

ui::TextLabel* SkeletonTreeRow::Name() const noexcept {
    return Ref().IsRenamable() ? editor_->Label() : SkeletonTreeRowView::Name();
}

ui::TextLabel* SkeletonTreeRow::Prefix() const noexcept {
    return prefix_.Get();
}

ui::InlineEditableText* SkeletonTreeRow::Editor() const noexcept {
    return Ref().IsRenamable() ? editor_.Get() : nullptr;
}

SkeletonRetargetCell* SkeletonTreeRow::Retargeting() const noexcept {
    return retargeting_.Get();
}

SkeletonBlendCell* SkeletonTreeRow::Blend() const noexcept {
    return blend_.Get();
}

Result<void> SkeletonTreeRow::ArrangeCells(const ui::Geometry& row) noexcept {
    if (!retargeting_) {
        return Result<void>::Success();
    }

    auto placed = ArrangeCell(*retargeting_, SkeletonRetargetColumn, row);
    return placed ? ArrangeCell(*blend_, SkeletonBlendColumn, row) : Move(placed);
}

Result<void> SkeletonTreeRow::ArrangeCell(ui::Element& cell, usize column,
                                          const ui::Geometry& row) noexcept {
    if (cell.GetVisibility() == ui::Visibility::Collapsed) {
        return Result<void>::Success();
    }

    const ui::HeaderColumnLayout place = tree_.Header()->ColumnLayout(column);
    return PlaceCell(cell, row, place.x + CellGap,
                     {math::Max(0.0f, place.width - CellGap * 2.0f), row.size.y});
}

Result<float> SkeletonTreeRow::ArrangeTitle(const ui::Geometry& row, float x,
                                            float width) noexcept {
    if (!editor_ || !Ref().IsRenamable()) {
        return SkeletonTreeRowView::ArrangeTitle(row, x, width);
    }

    float used = 0.0f;
    if (prefix_->GetVisibility() != ui::Visibility::Collapsed) {
        const Vec2 size = prefix_->GetDesiredSize();
        if (auto placed = PlaceCell(*prefix_, row, x, size); !placed) {
            return Result<float>::Failure(placed.Error());
        }

        used = size.x + CellGap;
    }

    float nameWidth = math::Max(0.0f, width - used);
    // 고치는 동안에는 상자가 자리를 다 쓴다.
    if (!editor_->IsInEditMode()) {
        nameWidth = math::Min(editor_->GetDesiredSize().x, nameWidth);
    }

    const auto placed = PlaceCell(*editor_, row, x + used, {nameWidth, row.size.y});
    return placed ? Result<float>::Success(used + nameWidth)
                  : Result<float>::Failure(placed.Error());
}

Result<void> SkeletonTreeRow::OnPaintOverlay(ui::PaintList& list, int32 layer) const noexcept {
    return hint_.Paint(list, layer, GetGeometry());
}

void SkeletonTreeRow::ApplyStyles(const ui::UiHostServices& host) noexcept {
    hint_.ApplyStyles(host);
}

ui::DragOverReply SkeletonTreeRow::OnDragOver(const ui::DragEvent& event) noexcept {
    return hint_.Set(*this, tree_.DragOverRow(Item().key, event));
}

void SkeletonTreeRow::OnDragLeave(const ui::DragEvent& event) noexcept {
    hint_.Reset(*this);
    tree_.LeaveRow(event);
}

bool SkeletonTreeRow::OnDrop(const ui::DragEvent& event) noexcept {
    hint_.Reset(*this);
    return tree_.DropOnRow(Item().key, event);
}

} // namespace rocks::editor
