#include <UiCore/Styles/GlassStyle.h>
#include <Core/Math/MathUtility.h>

namespace rocks::ui {

namespace {

bool IsNonNegative(float value) noexcept {
    return math::IsFinite(value) && value >= 0.0f;
}

bool IsUnit(float value) noexcept {
    return math::IsFinite(value) && value >= 0.0f && value <= 1.0f;
}

} // namespace

bool IsValidGlassStyle(const GlassStyle& style) noexcept {
    return IsNonNegative(style.blurStrength) && IsNonNegative(style.bezelWidth) &&
           IsNonNegative(style.thickness) && math::IsFinite(style.refractiveIndex) &&
           style.refractiveIndex >= MinGlassRefractiveIndex &&
           style.refractiveIndex <= MaxGlassRefractiveIndex && math::IsFinite(style.dispersion) &&
           style.dispersion >= 0.0f && style.dispersion <= MaxGlassDispersion &&
           IsNonNegative(style.saturation) && IsNonNegative(style.brightness) &&
           IsNonNegative(style.highlightLimit) && style.tint.IsFinite() && IsUnit(style.tint.a) &&
           IsUnit(style.cornerSmoothing) && math::IsFinite(style.lightAngle) &&
           IsNonNegative(style.rimIntensity) && IsNonNegative(style.rimBackIntensity) &&
           IsNonNegative(style.rimWidth) && IsNonNegative(style.mergeDistance) &&
           style.mergeDistance <= MaxGlassMergeDistance;
}

} // namespace rocks::ui
