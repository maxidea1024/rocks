#include "OutlinerRow.h"

#include "../LevelEditorLog.h"
#include "OutlinerView.h"

#include <Core/Diagnostics/Log.h>
#include <UiCore/PaintList.h>
#include <UiCore/Style.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Lists/ExpanderArrow.h>
#include <UiFramework/Lists/HeaderRow.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

// 칸 사이 간격이다(들여쓰기·화살표는 ExpanderArrow — UE 10·16).
constexpr float OutlinerCellGap = 4.0f;
// 올린 행·번갈이 행 바탕의 불투명도다(견본·Asset Browser 목록과 같다).
constexpr float OutlinerHoveredRowOpacity = 0.45f;
constexpr float OutlinerAlternateRowOpacity = 0.65f;

Result<void> PlaceOutlinerCell(ui::Element& child, const ui::Geometry& row, float x,
                               Vec2 size) noexcept {
    if (child.GetVisibility() == ui::Visibility::Collapsed) {
        return Result<void>::Success();
    }

    return child.ArrangeIfNeeded(
        row.MakeChild(size, {1, 0, 0, 1, x, (row.size.y - size.y) * 0.5f}, {}, {}));
}

} // namespace

OutlinerRow::OutlinerRow(Allocator& allocator, OutlinerView& view) noexcept
    : Element(allocator), allocator_(allocator), view_(view) {
}

OutlinerRow::~OutlinerRow() noexcept = default;

Result<void> OutlinerRow::Initialize() noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto expander = SharedPtr<ui::ExpanderArrow>::TryMake(allocator_, allocator_);
    auto label = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    auto type = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    if (!expander || !label || !type) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    auto ready = TryAddChild(expander.Value());
    if (ready) {
        ready = TryAddChild(label.Value());
    }

    if (ready) {
        ready = TryAddChild(type.Value());
    }

    if (!ready) {
        return ready;
    }

    expander_ = expander.Value();
    // 계층 선을 그린다(UE SSceneOutliner — SExpanderArrow ShouldDrawWires).
    expander_->SetDrawWires(true);
    label_ = label.Value();
    type_ = type.Value();
    type_->SetColor(ui::ColorRef::FromTheme(ui::ThemeSlot::White25));
    label_->SetVisibility(ui::Visibility::HitTestInvisible);
    type_->SetVisibility(ui::Visibility::HitTestInvisible);
    initialized_ = true;
    return Result<void>::Success();
}

Result<void> OutlinerRow::Bind(ui::TableItem item) noexcept {
    const OutlinerModel& model = view_.Model();
    const uint32 index = model.FindByKey(item.key);
    if (!initialized_ || index == OutlinerNoItem) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const OutlinerItem& entry = model.Item(index);
    item_ = item;
    expander_->Bind(item);
    auto bound = ui::BindPlainLabel(*label_, view_.Shaper(), Text::FromValue(entry.label.View()),
                                    ui::NormalFontSize);
    if (bound) {
        bound = ui::BindPlainLabel(*type_, view_.Shaper(), Text::FromValue(entry.type.View()),
                                   ui::NormalFontSize);
    }

    if (!bound) {
        Log::Warning(LogLevelEditor, "Outliner row {Key} could not be bound ({Error})", item.key,
                     ErrorCodeName(bound.Error()));
    }

    InvalidateLayout();
    return bound;
}

void OutlinerRow::SetSelected(bool selected) noexcept {
    if (selected_ != selected) {
        selected_ = selected;
        InvalidatePaint();
    }
}

uint64 OutlinerRow::Key() const noexcept {
    return item_.key;
}

ui::TextLabel* OutlinerRow::Label() const noexcept {
    return label_.Get();
}

ui::TextLabel* OutlinerRow::Type() const noexcept {
    return type_.Get();
}

Vec2 OutlinerRow::ComputeDesiredSize(float) const noexcept {
    return {0, OutlinerRowHeight};
}

Result<void> OutlinerRow::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    ui::HeaderRow* header = view_.Header();
    if (!initialized_ || header == nullptr) {
        return Result<void>::Success();
    }

    // 칸은 열 머리의 열 자리를 따른다(UE SMultiColumnTableRow).
    const ui::HeaderColumnLayout labelColumn = header->ColumnLayout(OutlinerLabelColumn);
    const ui::HeaderColumnLayout typeColumn = header->ColumnLayout(OutlinerTypeColumn);
    float x = labelColumn.x + OutlinerCellGap;
    const Vec2 expanderSize = expander_->ComputeDesiredSize(1);
    auto arranged = PlaceOutlinerCell(*expander_, geometry, x, {expanderSize.x, geometry.size.y});
    x += expanderSize.x + OutlinerCellGap;
    const float labelRight = labelColumn.x + labelColumn.width - OutlinerCellGap;
    if (arranged) {
        arranged =
            PlaceOutlinerCell(*label_, geometry, x,
                              {labelRight > x ? labelRight - x : 0.0f, label_->GetDesiredSize().y});
    }

    type_->SetVisibility(typeColumn.visible ? ui::Visibility::HitTestInvisible
                                            : ui::Visibility::Collapsed);
    if (arranged && typeColumn.visible) {
        const float width = typeColumn.width - 2 * OutlinerCellGap;
        arranged = PlaceOutlinerCell(*type_, geometry, typeColumn.x + OutlinerCellGap,
                                     {width > 0 ? width : 0.0f, type_->GetDesiredSize().y});
    }

    return arranged;
}

Result<void> OutlinerRow::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    ui::StyleBrush background;
    if (selected_) {
        background = ui::StyleBrush::Color(ui::ThemeSlot::Select);
    } else if (hoverCount_ != 0) {
        background = ui::StyleBrush::Color(ui::ThemeSlot::Hover);
        background.opacity = OutlinerHoveredRowOpacity;
    } else if (item_.listIndex % 2 != 0) {
        background = ui::StyleBrush::Color(ui::ThemeSlot::Header);
        background.opacity = OutlinerAlternateRowOpacity;
    } else {
        return Result<void>::Success();
    }

    return list.TryAddBrush(GetGeometry(), background.Resolve(list.Theme(), list.ColorContext()),
                            LinearColor{1, 1, 1, 1}, layer);
}

void OutlinerRow::OnMouseEnter(uint32) noexcept {
    if (++hoverCount_ == 1) {
        InvalidatePaint();
    }
}

void OutlinerRow::OnMouseLeave(uint32) noexcept {
    if (hoverCount_ != 0 && --hoverCount_ == 0) {
        InvalidatePaint();
    }
}

} // namespace rocks::editor
