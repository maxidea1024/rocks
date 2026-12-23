#include "ColorColumns.h"

#include <Core/Math/MathUtility.h>
#include <UiCore/PaintList.h>
#include <UiFramework/Colors/ColorPickerMath.h>
#include <ToolElements/Colors/ColorSpectrum.h>

namespace rocks::ui {

namespace {

constexpr float SpectrumMiddle = 0.5f;

// 정규 좌표(0..1)의 HSV다(UE 215–233행). 알파는 alpha.
LinearColor SpectrumColor(Vec2 normalized, float alpha) noexcept {
    const float x = math::Clamp(normalized.x, 0.0f, 1.0f);
    const float y = math::Clamp(normalized.y, 0.0f, 1.0f);
    const float hue = math::Min(HueDegreesPerTurn * x, HueSliderEnd);
    if (y > SpectrumMiddle) {
        return {hue, 1.0f, 2.0f * (1.0f - y), alpha};
    }

    return {hue, 2.0f * y, 1.0f, alpha};
}

} // namespace

ColorSpectrum::ColorSpectrum(Allocator& allocator) noexcept : ColorArea(allocator) {
}

Vec2 ColorSpectrum::ComputeDesiredSize(float) const noexcept {
    return ColorSpectrumSize;
}

Optional<uint32> ColorSpectrum::RegionAt(Vec2 local) const noexcept {
    const Vec2 size = GetGeometry().size;
    if (!(size.x > 0) || !(size.y > 0) || local.x < 0 || local.y < 0 || local.x > size.x ||
        local.y > size.y) {
        return {};
    }

    return 0u;
}

LinearColor ColorSpectrum::ColorAt(uint32, Vec2 point) const noexcept {
    const Vec2 size = GetGeometry().size;
    return SpectrumColor({point.x / size.x, point.y / size.y}, SelectedColor().a);
}

Vec2 ColorSpectrum::ClampToRegion(uint32, Vec2 point) const noexcept {
    const Vec2 size = GetGeometry().size;
    return {math::Clamp(point.x, 0.0f, size.x), math::Clamp(point.y, 0.0f, size.y)};
}

Optional<Vec2> ColorSpectrum::SelectorPoint(uint32) const noexcept {
    const LinearColor selected = SelectedColor();
    const bool full = selected.g >= 1.0f;
    if (!full && selected.b < 1.0f) {
        return {};
    }

    // S = 1이면 위에서 1 − min(V, 1)/2(V > 1은 순색 줄), 아니면 S/2(UE 175–185행).
    const float y = full ? 1.0f - math::Min(selected.b, 1.0f) * SpectrumMiddle
                         : math::Clamp(selected.g, 0.0f, 1.0f) * SpectrumMiddle;
    const Vec2 size = GetGeometry().size;
    return Vec2{WrapHue(selected.r) / HueDegreesPerTurn * size.x, y * size.y};
}

Optional<LinearColor> ColorSpectrum::StepByKey(input::Key key, float scale) const noexcept {
    const LinearColor selected = SelectedColor();
    const Vec2 size = GetGeometry().size;
    const Optional<Vec2> point = SelectorPoint(0);
    // 선택자가 없으면(스펙트럼 밖 색) 가운데 줄에서 시작한다.
    Vec2 normalized = point && size.x > 0 && size.y > 0
                          ? Vec2{point.Value().x / size.x, point.Value().y / size.y}
                          : Vec2{WrapHue(selected.r) / HueDegreesPerTurn, SpectrumMiddle};
    switch (key) {
    case input::Key::Left:
    case input::Key::Right: {
        LinearColor next = selected;
        const float step = ColorAreaHueStep * scale;
        next.r = WrapHue(selected.r + (key == input::Key::Right ? step : -step));
        return next;
    }
    case input::Key::Up:
        normalized.y -= ColorAreaUnitStep * scale;
        break;
    case input::Key::Down:
        normalized.y += ColorAreaUnitStep * scale;
        break;
    default:
        return {};
    }

    LinearColor next = SpectrumColor(normalized, selected.a);
    next.r = selected.r;
    return next;
}

Result<void> ColorSpectrum::PaintArea(PaintList& list, int32 layer) const noexcept {
    const Geometry& geometry = GetGeometry();
    // 열마다 흰색 → 순색(가운데) → 검정이다. 위 절반은 S에, 아래 절반은 V에 비례하므로 세로 세
    // 스톱이 정확하다(25.4절).
    return PaintColorColumns<3>(
        list, geometry, layer, [](float across, GradientStop(&stops)[3]) noexcept {
            stops[0] = {0, {1, 1, 1, 1}};
            stops[1] = {SpectrumMiddle, HsvToLinearColor({across * HueDegreesPerTurn, 1, 1, 1})};
            stops[2] = {1, {0, 0, 0, 1}};
        });
}

} // namespace rocks::ui
