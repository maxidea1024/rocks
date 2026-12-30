#include <UiCore/ColorRef.h>

#include <Core/Math/MathUtility.h>

namespace rocks::ui {

ColorRef ColorRef::FromTheme(ThemeSlot slot) noexcept {
    return {ColorSource::Theme, slot};
}

Result<ColorRef> ColorRef::FromThemeScaled(ThemeSlot slot, float saturationScale,
                                           float valueScale) noexcept {
    if (!math::IsFinite(saturationScale) || !math::IsFinite(valueScale) || saturationScale < 0.0f ||
        valueScale < 0.0f) {
        return Result<ColorRef>::Failure(ErrorCode::InvalidArgument);
    }

    ColorRef color = FromTheme(slot);
    color.saturationScale = saturationScale;
    color.valueScale = valueScale;
    return Result<ColorRef>::Success(color);
}

ColorRef ColorRef::Specified(LinearColor value) noexcept {
    return {ColorSource::Specified, ThemeSlot::White, value};
}

bool ColorRef::IsValid() const noexcept {
    return source <= ColorSource::Style && slot < ThemeSlot::Count && value.IsFinite() &&
           math::IsFinite(saturationScale) && math::IsFinite(valueScale) &&
           saturationScale >= 0.0f && valueScale >= 0.0f;
}

LinearColor ColorRef::Resolve(const ThemeColors& theme,
                              const StyleColorContext& context) const noexcept {
    switch (source) {
    case ColorSource::Theme: {
        const LinearColor color = theme.Get(slot);
        if (saturationScale == 1.0f && valueScale == 1.0f) {
            return color;
        }

        // UE LinearRGBToHSV → 배율 → HSVToLinearRGB(g = 채도, b = 명도).
        LinearColor hsv = color.LinearRGBToHSV();
        hsv.g = math::Clamp(hsv.g * saturationScale, 0.0f, 1.0f);
        hsv.b = math::Clamp(hsv.b * valueScale, 0.0f, 1.0f);
        return hsv.HSVToLinearRGB();
    }
    case ColorSource::Foreground:
        return context.foreground;
    case ColorSource::SubduedForeground: {
        auto subdued = context.foreground;
        subdued.a *= 0.6f;
        return subdued;
    }
    case ColorSource::Style:
        return context.style;
    case ColorSource::Specified:
        return value;
    }

    return {};
}
} // namespace rocks::ui
