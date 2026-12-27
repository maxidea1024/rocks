#include "InputKeyPickerRow.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <ToolElements/Filtering/WordHighlight.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Lists/ExpanderArrow.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::editor {

namespace input_key_picker_row_file {

namespace {

constexpr float CellGap = 4.0f;

} // namespace

} // namespace input_key_picker_row_file

using namespace input_key_picker_row_file;

InputKeyPickerRow::InputKeyPickerRow(Allocator& allocator) noexcept
    : Element(allocator), allocator_(allocator) {
}

InputKeyPickerRow::~InputKeyPickerRow() noexcept = default;

Result<void> InputKeyPickerRow::Initialize() noexcept {
    if (expander_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto expander = SharedPtr<ui::ExpanderArrow>::TryMake(allocator_, allocator_);
    auto icon = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    auto name = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    if (!expander || !icon || !name) {
        return Result<void>::Failure(!expander ? expander.Error()
                                     : !icon   ? icon.Error()
                                               : name.Error());
    }

    auto ready = TryAddChild(expander.Value());
    if (ready) {
        ready = TryAddChild(icon.Value());
    }

    if (ready) {
        ready = TryAddChild(name.Value());
    }

    if (ready) {
        expander_ = Move(expander.Value());
        icon_ = Move(icon.Value());
        icon_->SetDesiredSize(ui::icons::Icon16);
        icon_->SetVisibility(ui::Visibility::Collapsed);
        name_ = Move(name.Value());
        name_->SetVisibility(ui::Visibility::HitTestInvisible);
        name_->SetClipping(ui::ElementClipping::OnDemand);
    }

    return ready;
}

Result<void> InputKeyPickerRow::Bind(const ui::TableItem& item, const Content& content,
                                     const SharedPtr<ui::TextShaper>& shaper) noexcept {
    if (!expander_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    item_ = item;
    expander_->Bind(item);
    hasIcon_ = !content.icon.IsNull();
    icon_->SetVisibility(hasIcon_ ? ui::Visibility::HitTestInvisible : ui::Visibility::Collapsed);
    InvalidateLayout();
    if (hasIcon_) {
        if (auto painted = icon_->SetStyleBrush(
                ui::StyleBrush::Svg(content.icon, ui::icons::Icon16, ui::ThemeSlot::Foreground));
            !painted) {
            return painted;
        }
    }

    const ui::FontStyle font{.typeface = content.bold ? ui::Typeface::Bold : ui::Typeface::Regular,
                             .size = ui::NormalFontSize};
    auto bound = name_->BindText(content.name, shaper, font);
    return bound ? ui::HighlightWords(*name_, allocator_, content.words) : Move(bound);
}

ui::TextLabel* InputKeyPickerRow::Name() const noexcept {
    return name_.Get();
}

Vec2 InputKeyPickerRow::ComputeDesiredSize(float) const noexcept {
    return {0, InputKeyPickerRowHeight};
}

Result<void> InputKeyPickerRow::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!expander_) {
        return Result<void>::Success();
    }

    const auto placeCentered = [&geometry](ui::Element& child, Vec2 size, float x) noexcept {
        return child.ArrangeIfNeeded(
            geometry.MakeChild(size, {1, 0, 0, 1, x, (geometry.size.y - size.y) * 0.5f}, {}, {}));
    };
    float x = expander_->ComputeDesiredSize(1).x;
    auto placed = placeCentered(*expander_, {x, geometry.size.y}, 0);
    if (placed && hasIcon_) {
        placed = placeCentered(*icon_, ui::icons::Icon16, x);
        x += ui::icons::Icon16.x;
    }

    if (!placed) {
        return placed;
    }

    x += CellGap;
    const Vec2 text = name_->GetDesiredSize();
    const float width = math::Min(text.x, math::Max(0.0f, geometry.size.x - CellGap - x));
    return placeCentered(*name_, {width, text.y}, x);
}

} // namespace rocks::editor
