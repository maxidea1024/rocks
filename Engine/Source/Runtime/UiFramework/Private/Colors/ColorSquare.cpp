#include <Core/Math/MathUtility.h>
#include <UiCore/PaintList.h>
#include <UiFramework/Colors/ColorPickerMath.h>
#include <UiFramework/Colors/ColorSquare.h>

namespace rocks::ui {

namespace {

constexpr uint32 SquareRegion = 0;
constexpr uint32 BarRegion = 1;
constexpr uint32 SquareRegionCount = 2;

bool Inside(Box2<float> box, Vec2 point) noexcept {
    return point.x >= box.min.x && point.x <= box.max.x && point.y >= box.min.y &&
           point.y <= box.max.y;
}

Vec2 Clamp(Box2<float> box, Vec2 point) noexcept {
    return {math::Clamp(point.x, box.min.x, box.max.x), math::Clamp(point.y, box.min.y, box.max.y)};
}

} // namespace

ColorSquare::ColorSquare(Allocator& allocator) noexcept : ColorArea(allocator) {
}

Vec2 ColorSquare::ComputeDesiredSize(float) const noexcept {
    return {ColorSquareSide + ColorSquareBarGap + ColorSquareBarWidth, ColorSquareSide};
}

Box2<float> ColorSquare::SquareBounds() const noexcept {
    const Vec2 size = GetGeometry().size;
    const float side =
        math::Max(0.0f, math::Min(size.y, size.x - ColorSquareBarGap - ColorSquareBarWidth));
    return {{0, 0}, {side, side}};
}

Box2<float> ColorSquare::BarBounds() const noexcept {
    const Box2<float> square = SquareBounds();
    const float left = square.max.x + ColorSquareBarGap;
    return {{left, 0}, {left + ColorSquareBarWidth, square.max.y}};
}

uint32 ColorSquare::RegionCount() const noexcept {
    return SquareRegionCount;
}

Optional<uint32> ColorSquare::RegionAt(Vec2 local) const noexcept {
    if (SquareBounds().max.x > 0 && Inside(SquareBounds(), local)) {
        return SquareRegion;
    }

    if (Inside(BarBounds(), local)) {
        return BarRegion;
    }

    return {};
}

LinearColor ColorSquare::ColorAt(uint32 region, Vec2 point) const noexcept {
    LinearColor selected = SelectedColor();
    if (region == BarRegion) {
        const Box2<float> bar = BarBounds();
        const float height = bar.max.y - bar.min.y;
        if (height > 0) {
            selected.r =
                math::Min((point.y - bar.min.y) / height * HueDegreesPerTurn, HueSliderEnd);
        }

        return selected;
    }

    const Box2<float> square = SquareBounds();
    const float side = square.max.x - square.min.x;
    if (side > 0) {
        selected.g = math::Clamp((point.x - square.min.x) / side, 0.0f, 1.0f);
        selected.b = math::Clamp(1.0f - (point.y - square.min.y) / side, 0.0f, 1.0f);
    }

    return selected;
}

Vec2 ColorSquare::ClampToRegion(uint32 region, Vec2 point) const noexcept {
    return Clamp(region == BarRegion ? BarBounds() : SquareBounds(), point);
}

Optional<Vec2> ColorSquare::SelectorPoint(uint32 region) const noexcept {
    const LinearColor selected = SelectedColor();
    if (region == BarRegion) {
        const Box2<float> bar = BarBounds();
        return Vec2{(bar.min.x + bar.max.x) * 0.5f,
                    bar.min.y + WrapHue(selected.r) / HueDegreesPerTurn * (bar.max.y - bar.min.y)};
    }

    // V > 1(HDR)은 위 끝이다.
    const Box2<float> square = SquareBounds();
    const float side = square.max.x - square.min.x;
    return Vec2{square.min.x + math::Clamp(selected.g, 0.0f, 1.0f) * side,
                square.min.y + (1.0f - math::Clamp(selected.b, 0.0f, 1.0f)) * side};
}

float ColorSquare::DragScale(uint32) const noexcept {
    return SpectrumDragScale;
}

Optional<LinearColor> ColorSquare::StepByKey(input::Key key, float scale) const noexcept {
    LinearColor next = SelectedColor();
    const float unit = ColorAreaUnitStep * scale;
    const float hue = ColorAreaHueStep * scale;
    switch (key) {
    case input::Key::Left:
        next.g = math::Clamp(next.g - unit, 0.0f, 1.0f);
        break;
    case input::Key::Right:
        next.g = math::Clamp(next.g + unit, 0.0f, 1.0f);
        break;
    case input::Key::Up:
        next.b = math::Max(next.b + unit, 0.0f);
        break;
    case input::Key::Down:
        next.b = math::Max(next.b - unit, 0.0f);
        break;
    case input::Key::PageUp:
        next.r = WrapHue(next.r - hue);
        break;
    case input::Key::PageDown:
        next.r = WrapHue(next.r + hue);
        break;
    default:
        return {};
    }

    return next;
}

Result<void> ColorSquare::PaintArea(PaintList& list, int32 layer) const noexcept {
    const Geometry& geometry = GetGeometry();
    const Box2<float> square = SquareBounds();
    const Vec2 squareSize = square.max - square.min;
    if (!(squareSize.x > 0)) {
        return Result<void>::Success();
    }

    // 사각형: 흰색 → 순색(H) 가로 위에 투명 → 검정 세로(선형 혼합이라 정확하다).
    const Geometry squareGeometry =
        geometry.MakeChild(squareSize, {1, 0, 0, 1, square.min.x, square.min.y}, {}, {});
    const LinearColor pure = HsvToLinearColor({SelectedColor().r, 1, 1, 1});
    const GradientStop across[] = {{0, {1, 1, 1, 1}}, {1, pure}};
    auto painted = list.TryAddGradient(squareGeometry, across, GradientAxis::Horizontal, {}, layer);
    if (painted) {
        const GradientStop down[] = {{0, {0, 0, 0, 0}}, {1, {0, 0, 0, 1}}};
        painted = list.TryAddGradient(squareGeometry, down, GradientAxis::Vertical, {}, layer);
    }

    // 막대: 위 0° → 아래 360°(60°마다 일곱 스톱).
    const Box2<float> bar = BarBounds();
    GradientStop hue[HueGradientStops];
    for (usize i = 0; i < HueGradientStops; ++i) {
        const float position = static_cast<float>(i) / static_cast<float>(HueGradientStops - 1);
        hue[i] = {position, HsvToLinearColor({position * HueDegreesPerTurn, 1, 1, 1})};
    }

    if (painted) {
        painted = list.TryAddGradient(
            geometry.MakeChild(bar.max - bar.min, {1, 0, 0, 1, bar.min.x, bar.min.y}, {}, {}), hue,
            GradientAxis::Vertical, {}, layer);
    }

    return painted;
}

} // namespace rocks::ui
