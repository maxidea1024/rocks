#include "MessageLogCategoryRow.h"

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Style/ListRowColors.h>

#include <Core/Diagnostics/Log.h>
#include <UiCore/ColorRef.h>
#include <UiCore/PaintList.h>
#include <UiCore/Style.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

// 행 안 여백과 올린 행 바탕의 불투명도다(메시지 행과 같다).
constexpr float CategoryRowPadding = 6.0f;
constexpr float CategoryHoveredRowOpacity = 0.45f;

} // namespace

MessageLogCategoryRow::MessageLogCategoryRow(Allocator& allocator,
                                             SharedPtr<ui::TextShaper> shaper) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)) {
}

MessageLogCategoryRow::~MessageLogCategoryRow() noexcept = default;

Result<void> MessageLogCategoryRow::Initialize() noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto label = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    if (!label) {
        return Result<void>::Failure(label.Error());
    }

    label.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
    label.Value()->SetClipToBounds(true);
    label.Value()->SetColor(ListRowTextColor(selected_));
    if (auto added = TryAddChild(label.Value()); !added) {
        return added;
    }

    name_ = label.Value();
    initialized_ = true;
    return Result<void>::Success();
}

Result<void> MessageLogCategoryRow::Bind(ui::TableItem item, const Text& name) noexcept {
    if (!initialized_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto bound = ui::BindPlainLabel(*name_, shaper_, name, ui::NormalFontSize);
    if (!bound) {
        Log::Warning(LogEditorFramework,
                     "Message Log category row {Key} could not be bound ({Error})", item.key,
                     ErrorCodeName(bound.Error()));
    }

    InvalidateLayout();
    InvalidatePaint();
    return bound;
}

void MessageLogCategoryRow::SetSelected(bool selected) noexcept {
    if (selected_ != selected) {
        selected_ = selected;
        if (name_) {
            name_->SetColor(ListRowTextColor(selected_));
        }

        InvalidatePaint();
    }
}

Vec2 MessageLogCategoryRow::ComputeDesiredSize(float) const noexcept {
    return {0, MessageLogCategoryRowHeight};
}

Result<void> MessageLogCategoryRow::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!initialized_) {
        return Result<void>::Success();
    }

    const float height = name_->GetDesiredSize().y;
    const float width = geometry.size.x - 2 * CategoryRowPadding;
    return name_->ArrangeIfNeeded(geometry.MakeChild(
        {width > 0 ? width : 0.0f, height},
        {1, 0, 0, 1, CategoryRowPadding, (geometry.size.y - height) * 0.5f}, {}, {}));
}

Result<void> MessageLogCategoryRow::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    ui::StyleBrush background;
    if (selected_) {
        background = ui::StyleBrush::Color(ui::ThemeSlot::Select);
    } else if (hoverCount_ != 0) {
        background = ui::StyleBrush::Color(ui::ThemeSlot::Hover);
        background.opacity = CategoryHoveredRowOpacity;
    } else {
        return Result<void>::Success();
    }

    return list.TryAddBrush(GetGeometry(), background.Resolve(list.Theme(), list.ColorContext()),
                            LinearColor{1, 1, 1, 1}, layer);
}

void MessageLogCategoryRow::OnMouseEnter(uint32) noexcept {
    if (++hoverCount_ == 1) {
        InvalidatePaint();
    }
}

void MessageLogCategoryRow::OnMouseLeave(uint32) noexcept {
    if (hoverCount_ != 0 && --hoverCount_ == 0) {
        InvalidatePaint();
    }
}

} // namespace rocks::editor
