#include "ClothListRow.h"

#include "../EditorMeshLog.h"
#include "ClothList.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <EditorFramework/Style/ListRowColors.h>
#include <Localization/Loc.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <UiCore/PaintList.h>
#include <UiCore/Style.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Lists/ListView.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

constexpr TextLiteral MaskEnabledToolTipText =
    Loc("MeshEditor.Clothing.Masks.EnabledToolTip",
        "Sets whether this mask is enabled and can affect final parameters for its target "
        "parameter.");

// 칸 안 여백과 바탕은 컴포넌트 트리 행과 같다.
constexpr float ClothRowCellGap = 4.0f;
constexpr float ClothRowHoveredOpacity = 0.45f;
constexpr float ClothRowAlternateOpacity = 0.65f;

// 열 머리의 열 차례다(ClothMaskList::MakeHeader).
constexpr usize ClothEnabledColumn = 0;
constexpr usize ClothNameColumn = 1;
constexpr usize ClothTargetColumn = 2;

Result<void> PlaceClothCell(ui::Element& child, const ui::Geometry& row, float x,
                            Vec2 size) noexcept {
    return child.ArrangeIfNeeded(
        row.MakeChild(size, {1, 0, 0, 1, x, (row.size.y - size.y) * 0.5f}, {}, {}));
}

} // namespace

ClothListRow::ClothListRow(Allocator& allocator, ClothList& list) noexcept
    : Element(allocator), allocator_(allocator), list_(list), shownName_(allocator) {
}

ClothListRow::~ClothListRow() noexcept = default;

Result<void> ClothListRow::Initialize() noexcept {
    if (editor_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto editor = SharedPtr<ui::InlineEditableText>::TryMake(allocator_, allocator_, list_.Shaper(),
                                                             list_.PlatformServices());
    if (!editor) {
        return Result<void>::Failure(editor.Error());
    }

    auto ready = editor.Value()->Initialize(
        {.fontSize = ui::NormalFontSize,
         .isSelected = Delegate<bool()>::CreateLambda(
             [this]() noexcept { return selected_ && list_.CanRename(); }),
         .onVerifyTextChanged = Delegate<bool(StringView, Text&)>::CreateLambda(
             [this](StringView text, Text& error) noexcept {
                 return list_.ValidateName(text, error);
             }),
         .onTextCommitted = Delegate<void(StringView, ui::TextCommitReason)>::CreateLambda(
             [this](StringView text, ui::TextCommitReason reason) noexcept {
                 // 취소는 원래 글로 온다.
                 if (reason != ui::TextCommitReason::Cleared && text != shownName_.View() &&
                     item_.key != 0) {
                     list_.Rename(static_cast<uint32>(item_.key - 1), text);
                 } else if (item_.key != 0 && !list_.List()->IsRefreshPending()) {
                     // 고치는 동안 밖에서 바뀐 이름을 보인다. 실패는 Bind가 Warning으로 남긴다.
                     (void)Bind(item_);
                 }
             })});
    if (ready) {
        ready = TryAddChild(editor.Value());
    }

    if (!ready) {
        return ready;
    }

    editor_ = editor.Value();
    // 긴 이름은 칸 경계에서 자른다.
    editor_->SetClipping(ui::ElementClipping::OnDemand);
    return list_.Header() != nullptr ? BuildColumns() : Result<void>::Success();
}

Result<void> ClothListRow::BuildColumns() noexcept {
    auto check = SharedPtr<ui::CheckBox>::TryMake(allocator_, allocator_);
    auto target = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    if (!check || !target) {
        return Result<void>::Failure(!check ? check.Error() : target.Error());
    }

    check.Value()->SetOnChanged(
        Delegate<void(ui::CheckState)>::CreateLambda([this](ui::CheckState checked) noexcept {
            if (item_.key != 0) {
                list_.SetEnabledFlag(static_cast<uint32>(item_.key - 1),
                                     checked == ui::CheckState::Checked);
            }
        }));
    auto ready = ui::SetTextToolTip(*check.Value(), allocator_, list_.Shaper(),
                                    Text(MaskEnabledToolTipText));
    if (ready) {
        ready = TryAddChild(check.Value());
    }

    if (ready) {
        ready = TryAddChild(target.Value());
    }

    if (ready) {
        ready = ui::EnableEllipsis(*target.Value(), allocator_, list_.Shaper(), ui::NormalFontSize);
    }

    if (!ready) {
        return ready;
    }

    check_ = check.Value();
    target_ = target.Value();
    target_->SetColor(ListRowTextColor(selected_));
    return Result<void>::Success();
}

Result<void> ClothListRow::Bind(ui::TableItem item) noexcept {
    if (!editor_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (item_.key != item.key) {
        CancelEditing();
    }

    item_ = item;
    const bool editable = list_.State().CanEdit();
    editor_->SetReadOnly(!editable);
    ClothList::RowContent content(allocator_);
    auto bound = list_.Describe(static_cast<uint32>(item.key - 1), content);
    if (bound && !editor_->IsInEditMode()) {
        bound = shownName_.TryAssign(content.name.View());
        if (bound) {
            bound = editor_->SetText(shownName_.View());
        }
    }

    if (bound && check_) {
        bound =
            check_->SetState(content.enabled ? ui::CheckState::Checked : ui::CheckState::Unchecked);
        check_->SetEnabled(editable && content.canEnable);
    }

    if (bound && target_) {
        bound = ui::BindPlainLabel(*target_, list_.Shaper(), content.target, ui::NormalFontSize);
    }

    if (!bound) {
        Log::Warning(LogEditorMesh, "Clothing list row {Row} could not be shown: {Error}",
                     item.key - 1, ErrorCodeName(bound.Error()));
    }

    InvalidateLayout();
    return bound;
}

void ClothListRow::CancelEditing() noexcept {
    if (editor_) {
        editor_->CancelPendingEnter();
        editor_->CancelEditMode();
    }
}

void ClothListRow::SetSelected(bool selected) noexcept {
    if (selected_ != selected) {
        selected_ = selected;
        if (target_) {
            target_->SetColor(ListRowTextColor(selected_));
        }

        InvalidatePaint();
    }
}

ui::InlineEditableText* ClothListRow::Editor() const noexcept {
    return editor_.Get();
}

ui::CheckBox* ClothListRow::Check() const noexcept {
    return check_.Get();
}

ui::TextLabel* ClothListRow::Target() const noexcept {
    return target_.Get();
}

Vec2 ClothListRow::ComputeDesiredSize(float) const noexcept {
    return {0, ClothListRowHeight};
}

Result<void> ClothListRow::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!editor_) {
        return Result<void>::Success();
    }

    const ui::HeaderRow* header = list_.Header();
    if (header == nullptr || !check_) {
        const float width = math::Max(0.0f, geometry.size.x - ClothRowCellGap * 2);
        return PlaceClothCell(*editor_, geometry, ClothRowCellGap, {width, geometry.size.y});
    }

    const ui::HeaderColumnLayout enabled = header->ColumnLayout(ClothEnabledColumn);
    const ui::HeaderColumnLayout name = header->ColumnLayout(ClothNameColumn);
    const ui::HeaderColumnLayout target = header->ColumnLayout(ClothTargetColumn);
    const Vec2 box = check_->GetDesiredSize();
    // 켜기 칸은 오른쪽에 붙는다(UE HAlignCell Right).
    auto placed =
        PlaceClothCell(*check_, geometry,
                       enabled.x + math::Max(0.0f, enabled.width - box.x - ClothRowCellGap), box);
    if (placed) {
        placed =
            PlaceClothCell(*editor_, geometry, name.x + ClothRowCellGap,
                           {math::Max(0.0f, name.width - ClothRowCellGap * 2), geometry.size.y});
    }

    if (placed) {
        placed = PlaceClothCell(
            *target_, geometry, target.x + ClothRowCellGap,
            {math::Max(0.0f, target.width - ClothRowCellGap * 2), target_->GetDesiredSize().y});
    }

    return placed;
}

Result<void> ClothListRow::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    ui::StyleBrush background;
    if (selected_) {
        background = ui::StyleBrush::Color(ui::ThemeSlot::Select);
    } else if (hoverCount_ != 0) {
        background = ui::StyleBrush::Color(ui::ThemeSlot::Hover);
        background.opacity = ClothRowHoveredOpacity;
    } else if (item_.listIndex % 2 != 0) {
        background = ui::StyleBrush::Color(ui::ThemeSlot::Header);
        background.opacity = ClothRowAlternateOpacity;
    } else {
        return Result<void>::Success();
    }

    return list.TryAddBrush(GetGeometry(), background.Resolve(list.Theme(), list.ColorContext()),
                            LinearColor{1, 1, 1, 1}, layer);
}

void ClothListRow::OnMouseEnter(uint32) noexcept {
    if (++hoverCount_ == 1) {
        InvalidatePaint();
    }
}

void ClothListRow::OnMouseLeave(uint32) noexcept {
    if (hoverCount_ != 0 && --hoverCount_ == 0) {
        InvalidatePaint();
    }
}

} // namespace rocks::editor
