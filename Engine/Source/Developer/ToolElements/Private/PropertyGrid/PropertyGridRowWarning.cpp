#include "PropertyGridRowWarning.h"

#include "PropertyGridText.h"

#include <Core/Math/MathUtility.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <ToolElements/PropertyGrid/PropertyGridRowIndent.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::ui {

namespace {

constexpr Vec2 WarningIconSize{12, 12};

} // namespace

PropertyGridRowWarning::PropertyGridRowWarning(Allocator& allocator) noexcept : Element(allocator) {
}

Result<void> PropertyGridRowWarning::Initialize(PropertyGrid& grid, const PropertyGridItem& item,
                                                uint32 depth) noexcept {
    Allocator& allocator = grid.GridAllocator();
    const ThemeSlot color = item.nameWarningIsError ? ThemeSlot::Error : ThemeSlot::Warning;
    auto indent = SharedPtr<PropertyGridRowIndent>::TryMake(allocator, allocator);
    auto icon = SharedPtr<Frame>::TryMake(allocator, allocator);
    auto label = MakeGridLabel(allocator, grid.SharedShaper(), item.nameWarning.text,
                               Typeface::Regular, ColorRef::FromTheme(color));
    if (!indent || !icon || !label) {
        return Result<void>::Failure(!indent ? indent.Error()
                                     : !icon ? icon.Error()
                                             : label.Error());
    }

    indent_ = indent.Value();
    icon_ = icon.Value();
    label_ = label.Value();
    iconGap_ = grid.Spacing().warningIconGap;
    padding_ = grid.Spacing().warningPadding;
    indent_->SetDepth(depth);
    indent_->SetContinued(true);
    icon_->SetDesiredSize(WarningIconSize);
    icon_->SetVisibility(Visibility::HitTestInvisible);
    auto built = icon_->SetStyleBrush(StyleBrush::Svg(
        item.nameWarningIsError ? icons::Error : icons::Warning, WarningIconSize, color));
    if (built) {
        built = label_->SetLayoutOptions(0, text::TextAlignment::Left, true);
    }

    if (built) {
        built = TryAddChild(indent_);
    }

    if (built) {
        built = TryAddChild(icon_);
    }

    if (built) {
        built = TryAddChild(label_);
    }

    return built;
}

void PropertyGridRowWarning::SetContentStart(float start) noexcept {
    if (contentStart_ != start) {
        contentStart_ = start;
        InvalidateArrangement();
    }
}

Result<void> PropertyGridRowWarning::SetContentOpacity(float opacity) noexcept {
    if (!icon_ || !label_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto faded = icon_->SetRenderOpacity(opacity);
    if (faded) {
        faded = label_->SetRenderOpacity(opacity);
    }

    return faded;
}

float PropertyGridRowWarning::TextOffset() const noexcept {
    return padding_.x + WarningIconSize.x + iconGap_;
}

float PropertyGridRowWarning::TextWidth(float width) const noexcept {
    return math::Max(0.0f, width - contentStart_ - TextOffset() - padding_.z);
}

float PropertyGridRowWarning::HeightForText(float textHeight) const noexcept {
    return padding_.y + math::Max(WarningIconSize.y, textHeight) + padding_.w;
}

Vec2 PropertyGridRowWarning::ComputeDesiredSize(float) const noexcept {
    const Vec2 text = label_ ? label_->GetDesiredSize() : Vec2{};
    return {TextOffset() + text.x + padding_.z, HeightForText(text.y)};
}

Vec2 PropertyGridRowWarning::MeasureForWidth(float width) noexcept {
    const float text = label_ ? label_->MeasureForWidth(TextWidth(width)).y : 0.0f;
    return {width, HeightForText(text)};
}

Result<void> PropertyGridRowWarning::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!indent_ || !icon_ || !label_) {
        return Result<void>::Success();
    }

    // 띠는 여백까지 줄의 높이 전체다(행의 띠가 끊기지 않는다).
    auto arranged = indent_->ArrangeIfNeeded(
        geometry.MakeChild({indent_->GetDesiredSize().x, geometry.size.y}, {}, {}, {}));
    if (!arranged) {
        return arranged;
    }

    const float height = math::Max(0.0f, geometry.size.y - padding_.y - padding_.w);
    const float textWidth = TextWidth(geometry.size.x);
    const float textHeight = label_->MeasureForWidth(textWidth).y;
    const auto centered = [this, height](float content) noexcept {
        return padding_.y + math::Max(0.0f, height - content) * 0.5f;
    };
    arranged = icon_->ArrangeIfNeeded(geometry.MakeChild(
        WarningIconSize, {1, 0, 0, 1, contentStart_ + padding_.x, centered(WarningIconSize.y)}, {},
        {}));
    if (!arranged) {
        return arranged;
    }

    return label_->ArrangeIfNeeded(geometry.MakeChild(
        {textWidth, textHeight}, {1, 0, 0, 1, contentStart_ + TextOffset(), centered(textHeight)},
        {}, {}));
}

} // namespace rocks::ui
