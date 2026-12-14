#include "OutlinerActorPickerRow.h"

#include "../LevelEditorLog.h"
#include "OutlinerActorPicker.h"
#include "OutlinerRow.h"

#include <Core/Diagnostics/Log.h>
#include <UiCore/PaintList.h>
#include <UiCore/Style.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

// 칸 사이 간격과 아이콘 크기다(Outliner 행·Asset Browser 목록 행과 같은 값).
constexpr float PickerRowGap = 4.0f;
constexpr Vec2 PickerRowIconSize{16.0f, 16.0f};
// 올린 행 바탕의 불투명도다(Outliner 행과 같다).
constexpr float PickerRowHoveredOpacity = 0.45f;

Result<void> PlacePickerRowCell(ui::Element& child, const ui::Geometry& row, float x,
                                Vec2 size) noexcept {
    return child.ArrangeIfNeeded(
        row.MakeChild(size, {1, 0, 0, 1, x, (row.size.y - size.y) * 0.5f}, {}, {}));
}

} // namespace

OutlinerActorPickerRow::OutlinerActorPickerRow(Allocator& allocator,
                                               OutlinerActorPicker& picker) noexcept
    : Element(allocator), allocator_(allocator), picker_(picker) {
}

OutlinerActorPickerRow::~OutlinerActorPickerRow() noexcept = default;

Result<void> OutlinerActorPickerRow::Initialize() noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto icon = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto label = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    if (!icon || !label) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    icon.Value()->SetDesiredSize(PickerRowIconSize);
    auto ready = TryAddChild(icon.Value());
    if (ready) {
        ready = TryAddChild(label.Value());
    }

    if (!ready) {
        return ready;
    }

    icon_ = icon.Value();
    label_ = label.Value();
    icon_->SetVisibility(ui::Visibility::HitTestInvisible);
    label_->SetVisibility(ui::Visibility::HitTestInvisible);
    initialized_ = true;
    return Result<void>::Success();
}

Result<void> OutlinerActorPickerRow::Bind(ui::TableItem item) noexcept {
    const usize index = OutlinerActorPicker::IndexOfKey(item.key);
    const Span<const OutlinerAttachCandidate> candidates = picker_.Candidates();
    if (!initialized_ || index >= candidates.Size()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    item_ = item;
    auto bound = icon_->SetStyleBrush(
        ui::StyleBrush::Svg(picker_.IconAt(index), PickerRowIconSize, ui::ThemeSlot::Foreground));
    if (bound) {
        bound =
            ui::BindPlainLabel(*label_, picker_.Shaper(),
                               Text::FromValue(candidates[index].name.View()), ui::NormalFontSize);
    }

    if (!bound) {
        Log::Warning(LogLevelEditor, "Attach To picker row {Key} could not be bound ({Error})",
                     item.key, ErrorCodeName(bound.Error()));
    }

    InvalidateLayout();
    return bound;
}

StringView OutlinerActorPickerRow::Name() const noexcept {
    return label_ ? label_->GetText() : StringView();
}

Vec2 OutlinerActorPickerRow::ComputeDesiredSize(float) const noexcept {
    const float labelWidth = label_ ? label_->GetDesiredSize().x : 0.0f;
    return {PickerRowGap + PickerRowIconSize.x + PickerRowGap + labelWidth + PickerRowGap,
            OutlinerRowHeight};
}

Result<void> OutlinerActorPickerRow::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!initialized_) {
        return Result<void>::Success();
    }

    float x = PickerRowGap;
    auto arranged = PlacePickerRowCell(*icon_, geometry, x, PickerRowIconSize);
    x += PickerRowIconSize.x + PickerRowGap;
    if (arranged) {
        const float width = geometry.size.x - x - PickerRowGap;
        arranged = PlacePickerRowCell(*label_, geometry, x,
                                      {width > 0 ? width : 0.0f, label_->GetDesiredSize().y});
    }

    return arranged;
}

Result<void> OutlinerActorPickerRow::OnPaint(ui::PaintList& list, int32 layer) const noexcept {
    if (hoverCount_ == 0) {
        return Result<void>::Success();
    }

    ui::StyleBrush background = ui::StyleBrush::Color(ui::ThemeSlot::Hover);
    background.opacity = PickerRowHoveredOpacity;
    return list.TryAddBrush(GetGeometry(), background.Resolve(list.Theme(), list.ColorContext()),
                            LinearColor{1, 1, 1, 1}, layer);
}

void OutlinerActorPickerRow::OnMouseEnter(uint32) noexcept {
    if (++hoverCount_ == 1) {
        InvalidatePaint();
    }
}

void OutlinerActorPickerRow::OnMouseLeave(uint32) noexcept {
    if (hoverCount_ != 0 && --hoverCount_ == 0) {
        InvalidatePaint();
    }
}

} // namespace rocks::editor
