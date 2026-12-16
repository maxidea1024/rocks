#include <UiWidget/Core/WidgetBrush.generated.h>

#include <Core/Math/MathUtility.h>

namespace rocks::ui {

namespace {

bool WidgetBrushNonNegative(Vec4 value) noexcept {
    return value.IsFinite() && value.x >= 0 && value.y >= 0 && value.z >= 0 && value.w >= 0;
}

Result<BrushMode> WidgetBrushMode(WidgetBrushDrawType drawAs) noexcept {
    switch (drawAs) {
    case WidgetBrushDrawType::NoDrawType:
        return Result<BrushMode>::Success(BrushMode::None);
    case WidgetBrushDrawType::Box:
        return Result<BrushMode>::Success(BrushMode::Box);
    case WidgetBrushDrawType::Border:
        return Result<BrushMode>::Success(BrushMode::Border);
    case WidgetBrushDrawType::Image:
        return Result<BrushMode>::Success(BrushMode::Image);
    case WidgetBrushDrawType::RoundedBox:
        return Result<BrushMode>::Success(BrushMode::RoundedBox);
    }

    return Result<BrushMode>::Failure(ErrorCode::InvalidArgument);
}

Result<BrushRounding> WidgetBrushRoundingMode(WidgetBrushRounding rounding) noexcept {
    switch (rounding) {
    case WidgetBrushRounding::FixedRadius:
        return Result<BrushRounding>::Success(BrushRounding::Fixed);
    case WidgetBrushRounding::HalfHeightRadius:
        return Result<BrushRounding>::Success(BrushRounding::HalfHeight);
    }

    return Result<BrushRounding>::Failure(ErrorCode::InvalidArgument);
}

} // namespace

Result<StyleBrush> ToStyleBrush(const WidgetBrush& brush) noexcept {
    auto mode = WidgetBrushMode(brush.drawAs);
    auto rounding = WidgetBrushRoundingMode(brush.rounding);
    const bool sizeValid =
        brush.imageSize.IsFinite() && brush.imageSize.x >= 0 && brush.imageSize.y >= 0;
    const bool marginValid = WidgetBrushNonNegative(brush.margin) &&
                             brush.margin.x + brush.margin.z <= 1 &&
                             brush.margin.y + brush.margin.w <= 1;
    const bool outlineValid = WidgetBrushNonNegative(brush.cornerRadii) &&
                              brush.outlineColor.IsFinite() && math::IsFinite(brush.outlineWidth) &&
                              brush.outlineWidth >= 0;
    if (!mode || !rounding || !brush.tint.IsFinite() || !sizeValid || !marginValid ||
        !outlineValid) {
        return Result<StyleBrush>::Failure(ErrorCode::InvalidArgument);
    }

    StyleBrush converted;
    converted.mode = mode.Value();
    converted.fill = ColorRef::Specified(brush.tint);
    converted.outlineColor = ColorRef::Specified(brush.outlineColor);
    converted.outlineWidth = brush.outlineWidth;
    converted.cornerRadii = brush.cornerRadii;
    converted.rounding = rounding.Value();
    converted.imageSize = brush.imageSize;
    converted.margin = brush.margin;
    return Result<StyleBrush>::Success(converted);
}

} // namespace rocks::ui
