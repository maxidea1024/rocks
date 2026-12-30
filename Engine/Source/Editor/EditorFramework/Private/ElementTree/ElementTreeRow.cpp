#include "ElementTreeRow.h"

#include "ElementTreeText.h"
#include "ElementTreeView.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <UiCore/ColorRef.h>
#include <UiCore/PaintList.h>
#include <UiCore/Style.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Lists/ExpanderArrow.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

// 칸 사이 간격이다(Outliner 행과 같다).
constexpr float ElementTreeCellGap = 4.0f;
// 올린 행·번갈이 행 바탕의 불투명도다(Outliner 행과 같다).
constexpr float ElementTreeHoveredRowOpacity = 0.45f;
constexpr float ElementTreeAlternateRowOpacity = 0.65f;

Result<void> PlaceCell(ui::Element& child, const ui::Geometry& row, float x, Vec2 size) noexcept {
    if (child.GetVisibility() == ui::Visibility::Collapsed) {
        return Result<void>::Success();
    }

    return child.ArrangeIfNeeded(
        row.MakeChild(size, {1, 0, 0, 1, x, (row.size.y - size.y) * 0.5f}, {}, {}));
}

} // namespace

ElementTreeRow::ElementTreeRow(Allocator& allocator, ElementTreeView& view) noexcept
    : Element(allocator), allocator_(allocator), view_(view) {
}

ElementTreeRow::~ElementTreeRow() noexcept = default;

Result<void> ElementTreeRow::Initialize() noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto expander = SharedPtr<ui::ExpanderArrow>::TryMake(allocator_, allocator_);
    if (!expander) {
        return Result<void>::Failure(expander.Error());
    }

    Result<void> ready = TryAddChild(expander.Value());
    for (usize index = 0; ready && index < CellCount; ++index) {
        auto cell = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
        if (!cell) {
            return Result<void>::Failure(cell.Error());
        }

        cell.Value()->SetVisibility(ui::Visibility::HitTestInvisible);
        // 칸보다 긴 글은 칸 경계에서 자른다(옆 열을 덮지 않게).
        cell.Value()->SetClipToBounds(true);
        ready = TryAddChild(cell.Value());
        cells_[index] = cell.Value();
    }

    if (!ready) {
        return ready;
    }

    expander_ = expander.Value();
    // 계층 선을 그린다(UE 반사기 트리와 Outliner처럼).
    expander_->SetDrawWires(true);
    // 값 칸은 흐린 색이다(형식 이름이 눈에 먼저 든다 — Outliner Type 칸과 같다).
    for (usize index = 1; index < CellCount; ++index) {
        cells_[index]->SetColor(ui::ColorRef{ui::ColorSource::SubduedForeground});
    }

    initialized_ = true;
    return Result<void>::Success();
}

Result<void> ElementTreeRow::Bind(ui::TableItem item, const ElementTreeEntry& entry) noexcept {
    if (!initialized_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    item_ = item;
    expander_->Bind(item);
    const SharedPtr<ui::TextShaper>& shaper = view_.Shaper();
    const Text texts[CellCount] = {
        Text::FromValue(entry.type != nullptr ? StringView(entry.type->name) : StringView{}),
        ElementTreeVisibilityText(entry.visibility), ElementTreeSizeText(entry.desiredSize),
        ElementTreePositionText(entry.position), ElementTreeSizeText(entry.size)};
    Result<void> bound = Result<void>::Success();
    for (usize index = 0; bound && index < CellCount; ++index) {
        bound = ui::BindPlainLabel(*cells_[index], shaper, texts[index], ui::NormalFontSize);
    }

    if (!bound) {
        Log::Warning(LogEditorFramework, "Element Tree row {Key} could not be bound ({Error})",
                     item.key, ErrorCodeName(bound.Error()));
    }

    InvalidateLayout();
    return bound;
}

void ElementTreeRow::SetSelected(bool selected) noexcept {
    if (selected_ != selected) {
        selected_ = selected;
        InvalidatePaint();
    }
}

ui::TextLabel* ElementTreeRow::Cell(ElementTreeColumn column) const noexcept {
    const auto index = static_cast<usize>(column);
    return index < CellCount ? cells_[index].Get() : nullptr;
}

Vec2 ElementTreeRow::ComputeDesiredSize(float) const noexcept {
    return {0, ElementTreeRowHeight};
}

Result<void> ElementTreeRow::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    ui::HeaderRow* header = view_.Header();
    if (!initialized_ || header == nullptr) {
        return Result<void>::Success();
    }

    // 칸은 열 머리의 열 자리를 따른다(UE SMultiColumnTableRow). 첫 열은 화살표 뒤에 이름이다.
    const ui::HeaderColumnLayout first = header->ColumnLayout(0);
    float x = first.x + ElementTreeCellGap;
    const Vec2 expanderSize = expander_->ComputeDesiredSize(1);
    auto arranged = PlaceCell(*expander_, geometry, x, {expanderSize.x, geometry.size.y});
    x += expanderSize.x + ElementTreeCellGap;
    if (arranged) {
        const float right = first.x + first.width - ElementTreeCellGap;
        arranged = PlaceCell(*cells_[0], geometry, x,
                             {right > x ? right - x : 0.0f, cells_[0]->GetDesiredSize().y});
    }

    for (usize index = 1; arranged && index < CellCount; ++index) {
        const ui::HeaderColumnLayout column = header->ColumnLayout(index);
        ui::TextLabel& cell = *cells_[index];
        cell.SetVisibility(column.visible ? ui::Visibility::HitTestInvisible
                                          : ui::Visibility::Collapsed);
        if (column.visible) {
            const float width = column.width - 2 * ElementTreeCellGap;
            arranged = PlaceCell(cell, geometry, column.x + ElementTreeCellGap,
                                 {width > 0 ? width : 0.0f, cell.GetDesiredSize().y});
        }
    }

    return arranged;
}

Result<void> ElementTreeRow::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    ui::StyleBrush background;
    if (selected_) {
        background = ui::StyleBrush::Color(ui::ThemeSlot::Select);
    } else if (hoverCount_ != 0) {
        background = ui::StyleBrush::Color(ui::ThemeSlot::Hover);
        background.opacity = ElementTreeHoveredRowOpacity;
    } else if (item_.listIndex % 2 != 0) {
        background = ui::StyleBrush::Color(ui::ThemeSlot::Header);
        background.opacity = ElementTreeAlternateRowOpacity;
    } else {
        return Result<void>::Success();
    }

    return list.TryAddBrush(GetGeometry(), background.Resolve(list.Theme(), list.ColorContext()),
                            LinearColor{1, 1, 1, 1}, layer);
}

void ElementTreeRow::OnMouseEnter(uint32) noexcept {
    if (++hoverCount_ == 1) {
        InvalidatePaint();
    }
}

void ElementTreeRow::OnMouseLeave(uint32) noexcept {
    if (hoverCount_ != 0 && --hoverCount_ == 0) {
        InvalidatePaint();
    }
}

} // namespace rocks::editor
