#include "OutlinerPickerRow.h"

#include "../LevelEditorLog.h"
#include "OutlinerPicker.h"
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

Result<void> PlacePickerRowCell(ui::Element& child, const ui::Geometry& row, float x,
                                Vec2 size) noexcept {
    return child.ArrangeIfNeeded(
        row.MakeChild(size, {1, 0, 0, 1, x, (row.size.y - size.y) * 0.5f}, {}, {}));
}

} // namespace

OutlinerPickerRow::OutlinerPickerRow(Allocator& allocator, OutlinerPicker& picker) noexcept
    : Element(allocator), allocator_(allocator), picker_(picker) {
}

OutlinerPickerRow::~OutlinerPickerRow() noexcept = default;

Result<void> OutlinerPickerRow::Initialize() noexcept {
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

Result<void> OutlinerPickerRow::Bind(ui::TableItem item) noexcept {
    const usize index = OutlinerPicker::IndexOfKey(item.key);
    const Span<const OutlinerPickerEntry> entries = picker_.Entries();
    if (!initialized_ || index >= entries.Size()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    item_ = item;
    const OutlinerPickerEntry& entry = entries[index];
    // 색을 정하지 않은 아이콘은 이름처럼 목록이 물려준 색을 따른다(고르면 밝아진다).
    auto bound = icon_->SetStyleBrush(
        entry.iconColor.HasValue()
            ? ui::StyleBrush::Svg(entry.icon, PickerRowIconSize, entry.iconColor.Value())
            : ui::StyleBrush::SvgForeground(entry.icon, PickerRowIconSize));
    if (bound) {
        bound = ui::BindPlainLabel(*label_, picker_.Shaper(), Text::FromValue(entry.name.View()),
                                   ui::NormalFontSize);
    }

    if (!bound) {
        Log::Warning(LogLevelEditor, "Outliner picker row {Key} could not be bound ({Error})",
                     item.key, ErrorCodeName(bound.Error()));
    }

    InvalidateLayout();
    return bound;
}

StringView OutlinerPickerRow::Name() const noexcept {
    return label_ ? label_->GetText() : StringView();
}

Vec2 OutlinerPickerRow::ComputeDesiredSize(float) const noexcept {
    const float labelWidth = label_ ? label_->GetDesiredSize().x : 0.0f;
    return {PickerRowGap + PickerRowIconSize.x + PickerRowGap + labelWidth + PickerRowGap,
            OutlinerRowHeight};
}

Result<void> OutlinerPickerRow::Arrange(const ui::Geometry& geometry) noexcept {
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

} // namespace rocks::editor
