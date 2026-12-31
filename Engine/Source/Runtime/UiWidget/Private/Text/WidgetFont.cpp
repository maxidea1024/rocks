#include <UiWidget/Text/WidgetFont.h>
#include <Core/Math/MathUtility.h>

namespace rocks::ui {

Result<void> WidgetFont::TryAssign(const WidgetFont& other) noexcept {
    String name(typeface.GetAllocator());
    if (auto copied = name.TryAssign(other.typeface.View()); !copied) {
        return copied;
    }

    if (auto assigned = asset.TryAssign(other.asset); !assigned) {
        return assigned;
    }

    typeface.Swap(name);
    letterSpacing = other.letterSpacing;
    skew = other.skew;
    return Result<void>::Success();
}

bool WidgetFont::operator==(const WidgetFont& other) const noexcept {
    return asset == other.asset && typeface.View() == other.typeface.View() &&
           letterSpacing == other.letterSpacing && skew == other.skew;
}

Result<FontStyle> ToFontStyle(const WidgetFont& font, float size) noexcept {
    if (!math::IsFinite(size) || size <= 0 || !math::IsFinite(font.skew)) {
        return Result<FontStyle>::Failure(ErrorCode::InvalidArgument);
    }

    FontStyle style{.size = size,
                    .letterSpacing = font.letterSpacing,
                    .skew = font.skew,
                    .font = UiAssetKey{font.asset.asset.value}};
    if (!font.typeface.View().IsEmpty()) {
        auto typeface = FindOrAddTypeface(font.typeface.View());
        if (!typeface) {
            return Result<FontStyle>::Failure(typeface.Error());
        }

        style.typeface = typeface.Value();
    }

    return Result<FontStyle>::Success(style);
}

} // namespace rocks::ui
