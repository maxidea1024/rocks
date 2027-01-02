#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "IkRigTreeRow.h"

#include "../../AssetName.h"
#include "../IkRigEdits.h"
#include "../IkRigSnapshot.h"
#include "../IkRigState.h"
#include "IkRigTree.h"
#include "IkRigTreeSource.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Localization/Loc.h>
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

namespace ik_rig_tree_row {

constexpr TextLiteral PelvisText = Loc("IkRigEditor.Hierarchy.Pelvis", "Pelvis");
constexpr TextLiteral LostText =
    Loc("IkRigEditor.Hierarchy.Lost", "The preview mesh does not have the bone of this element.");

constexpr ui::VectorImageKey BoneIcon = ui::VectorImageKey::FromPath("MeshEditor/Bone");
constexpr ui::VectorImageKey ExcludedBoneIcon =
    ui::VectorImageKey::FromPath("MeshEditor/BoneNonWeighted");
constexpr ui::VectorImageKey BoneSettingsIcon =
    ui::VectorImageKey::FromPath("IkRigEditor/BoneSettings");
constexpr ui::VectorImageKey GoalIcon = ui::VectorImageKey::FromPath("IkRigEditor/Goal");
constexpr ui::VectorImageKey GoalSettingsIcon =
    ui::VectorImageKey::FromPath("IkRigEditor/GoalSettings");

} // namespace ik_rig_tree_row

IkRigTreeRow::IkRigTreeRow(Allocator& allocator, IkRigTree& tree) noexcept
    : SkeletonTreeRowView(allocator, tree), allocator_(allocator), tree_(tree),
      shownName_(allocator) {
}

IkRigTreeRow::~IkRigTreeRow() noexcept = default;

Result<void> IkRigTreeRow::Initialize() noexcept {
    if (auto ready = SkeletonTreeRowView::Initialize(); !ready) {
        return ready;
    }

    auto editor = MakeEditor();
    auto chain = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    if (!editor || !chain) {
        return Result<void>::Failure(!editor ? editor.Error() : chain.Error());
    }

    Result<void> ready = TryAddChild(editor.Value());
    ready = ready ? TryAddChild(chain.Value()) : Move(ready);
    if (!ready) {
        return ready;
    }

    editor_ = Move(editor.Value());
    editor_->SetVisibility(ui::Visibility::Collapsed);
    editor_->SetClipping(ui::ElementClipping::OnDemand);
    chain_ = Move(chain.Value());
    chain_->SetVisibility(ui::Visibility::Collapsed);
    chain_->SetClipping(ui::ElementClipping::OnDemand);
    return Result<void>::Success();
}

Result<SharedPtr<ui::InlineEditableText>> IkRigTreeRow::MakeEditor() noexcept {
    using Made = Result<SharedPtr<ui::InlineEditableText>>;
    auto editor = SharedPtr<ui::InlineEditableText>::TryMake(allocator_, allocator_, tree_.Shaper(),
                                                             tree_.PlatformServices());
    if (!editor) {
        return editor;
    }

    // 여럿을 골랐을 때 다시 누르는 것은 하나로 좁히는 것이지 이름 바꾸기가 아니다.
    auto ready = editor.Value()->Initialize(
        {.fontSize = ui::NormalFontSize,
         .isSelected = Delegate<bool()>::CreateLambda([this]() noexcept {
             const Span<const SkeletonItemRef> picked = tree_.Rig().Selection().Items();
             return picked.Size() == 1 && picked[0] == Ref();
         }),
         .onTextCommitted = Delegate<void(StringView, ui::TextCommitReason)>::CreateLambda(
             [this](StringView text, ui::TextCommitReason reason) noexcept {
                 HandleCommitted(text, reason == ui::TextCommitReason::Cleared);
             })});
    return ready ? Move(editor) : Made::Failure(ready.Error());
}

void IkRigTreeRow::HandleCommitted(StringView text, bool isCancelled) noexcept {
    if (Item().key == 0) {
        return;
    }

    // 취소는 원래 글로 온다. 빈 글은 버린다.
    const StringView name = text.TrimAscii();
    const Optional<IkRigItem> goal = tree_.Rig().ItemOf(Ref());
    if (!isCancelled && goal && tree_.Edits() != nullptr && !name.IsEmpty() &&
        name != shownName_.View()) {
        // 겹치는 이름에는 번호를 붙인다. 실패는 편집이 알린다.
        (void)tree_.Edits()->RenameGoal(goal->name, name);
    }

    if (!tree_.List()->IsRefreshPending()) {
        // 고치지 못한 글을 되돌린다. 실패는 Bind가 Warning으로 남긴다.
        (void)Bind(Item());
    }
}

void IkRigTreeRow::CancelEditing() noexcept {
    if (editor_) {
        editor_->CancelPendingEnter();
        editor_->CancelEditMode();
    }
}

void IkRigTreeRow::OnItemChanging() noexcept {
    CancelEditing();
    hint_.Reset(*this);
}

// ---- 모양 ----

bool IkRigTreeRow::IsGoal() const noexcept {
    const Optional<IkRigItem> item = tree_.Rig().ItemOf(Ref());
    return item && item->kind == IkRigItemKind::Goal;
}

ui::VectorImageKey IkRigTreeRow::IconOf(const SkeletonItem& entry) const noexcept {
    using namespace ik_rig_tree_row;
    const Optional<IkRigItem> item = tree_.Rig().ItemOf(entry.ref);
    if (!item) {
        return BoneIcon;
    }

    switch (item->kind) {
    case IkRigItemKind::Goal:
        return GoalIcon;
    case IkRigItemKind::GoalSettings:
        return GoalSettingsIcon;
    case IkRigItemKind::BoneSettings:
        return BoneSettingsIcon;
    case IkRigItemKind::Bone:
        break;
    }

    const IkRigState* const state = tree_.State();
    return state != nullptr && state->Snapshot().excludedBones.Contains(item->name)
               ? ExcludedBoneIcon
               : BoneIcon;
}

bool IkRigTreeRow::IsSlanted(const SkeletonItem& entry) const noexcept {
    const Optional<IkRigItem> item = tree_.Rig().ItemOf(entry.ref);
    return item && tree_.Rig().Facts().IsConnected(*item, tree_.ShownSolver());
}

ui::ColorRef IkRigTreeRow::TitleColorOf(uint32 item) const noexcept {
    if (tree_.Rig().IsLost(item)) {
        return ui::ColorRef::FromTheme(ui::ThemeSlot::Warning);
    }

    return IsSlanted(tree_.Rig().Model().Items()[item])
               ? ui::ColorRef{ui::ColorSource::Foreground}
               : ui::ColorRef{ui::ColorSource::SubduedForeground};
}

Text IkRigTreeRow::ToolTipOf(const SkeletonItem& entry) const noexcept {
    return tree_.Rig().IsLost(tree_.Rig().Model().Find(entry.ref)) ? Text(ik_rig_tree_row::LostText)
                                                                   : Text();
}

Result<void> IkRigTreeRow::BindName(uint32 item) noexcept {
    const bool isGoal = IsGoal();
    editor_->SetVisibility(isGoal ? ui::Visibility::Visible : ui::Visibility::Collapsed);
    ShowTitle(!isGoal);
    if (!isGoal) {
        return SkeletonTreeRowView::BindName(item);
    }

    const SkeletonModel& model = tree_.Rig().Model();
    editor_->SetReadOnly(!tree_.CanEdit());
    editor_->Label()->SetColor(TitleColorOf(item));
    if (editor_->IsInEditMode()) {
        return Result<void>::Success();
    }

    const StringView name = model.TextOf(item);
    Result<void> bound = shownName_.TryAssign(name);
    bound = bound ? editor_->SetTypeface(IsSlanted(model.Items()[item]) ? ui::Typeface::Italic
                                                                        : ui::Typeface::Regular)
                  : Move(bound);
    bound = bound ? editor_->SetText(name) : Move(bound);
    return bound ? HighlightSkeletonName(allocator_, *editor_->Label(), name, name,
                                         tree_.SearchText())
                 : Move(bound);
}

Result<void> IkRigTreeRow::BindCells(uint32 item) noexcept {
    const Optional<IkRigItem> shown = tree_.Rig().ItemAt(item);
    const IkRigTreeFacts& facts = tree_.Rig().Facts();
    Text text;
    if (shown && facts.IsPelvis(*shown)) {
        text = Text(ik_rig_tree_row::PelvisText);
    } else if (shown && tree_.State() != nullptr) {
        text = ReadNameText(*tree_.State()->Args().packages, facts.ChainOf(*shown));
    }

    const bool isEmpty = text.IsEmpty();
    chain_->SetVisibility(isEmpty ? ui::Visibility::Collapsed : ui::Visibility::HitTestInvisible);
    return isEmpty ? Result<void>::Success()
                   : chain_->BindText(Move(text), tree_.Shaper(), {.size = ui::NormalFontSize});
}

// ---- 배치 ----

Result<float> IkRigTreeRow::ArrangeTitle(const ui::Geometry& row, float x, float width) noexcept {
    if (Editor() == nullptr) {
        return SkeletonTreeRowView::ArrangeTitle(row, x, width);
    }

    // 고치는 동안에는 상자가 자리를 다 쓴다.
    const float used =
        editor_->IsInEditMode() ? width : math::Min(editor_->GetDesiredSize().x, width);
    const auto placed = PlaceCell(*editor_, row, x, {used, row.size.y});
    return placed ? Result<float>::Success(used) : Result<float>::Failure(placed.Error());
}

Result<void> IkRigTreeRow::ArrangeCells(const ui::Geometry& row) noexcept {
    if (!chain_ || chain_->GetVisibility() == ui::Visibility::Collapsed) {
        return Result<void>::Success();
    }

    const ui::HeaderColumnLayout place = tree_.Header()->ColumnLayout(IkRigTreeChainColumn);
    return PlaceCell(*chain_, row, place.x + CellGap,
                     {math::Max(0.0f, place.width - CellGap * 2.0f), chain_->GetDesiredSize().y});
}

ui::TextLabel* IkRigTreeRow::Name() const noexcept {
    return Editor() != nullptr ? editor_->Label() : SkeletonTreeRowView::Name();
}

ui::InlineEditableText* IkRigTreeRow::Editor() const noexcept {
    return editor_ && editor_->GetVisibility() != ui::Visibility::Collapsed ? editor_.Get()
                                                                            : nullptr;
}

ui::TextLabel* IkRigTreeRow::Chain() const noexcept {
    return chain_.Get();
}

// ---- 놓기 ----

Result<void> IkRigTreeRow::OnPaintOverlay(ui::PaintList& list, int32 layer) const noexcept {
    return hint_.Paint(list, layer, GetGeometry());
}

void IkRigTreeRow::ApplyStyles(const ui::UiHostServices& host) noexcept {
    hint_.ApplyStyles(host);
}

ui::DragOverReply IkRigTreeRow::OnDragOver(const ui::DragEvent& event) noexcept {
    return hint_.Set(*this, tree_.DragOverRow(Item().key, event));
}

void IkRigTreeRow::OnDragLeave(const ui::DragEvent& event) noexcept {
    hint_.Reset(*this);
    tree_.LeaveRow(event);
}

bool IkRigTreeRow::OnDrop(const ui::DragEvent& event) noexcept {
    hint_.Reset(*this);
    return tree_.DropOnRow(Item().key, event);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
