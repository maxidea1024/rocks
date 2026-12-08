#include <Core/Math/MathUtility.h>
#include <UiCore/Checkerboard.h>
#include <UiFramework/Colors/ColorBlock.h>
#include <UiFramework/Colors/ColorPickerMath.h>

namespace rocks::ui {

namespace {

// 긴 축 from..to 구간을 전체 모양의 UV 구간으로 기록한다(25.2절 — 둥근 모서리가 이어진다).
Result<void> AddSegment(PaintList& list, const Geometry& geometry, bool horizontal, float from,
                        float to, LinearColor start, LinearColor end, Vec4 radius,
                        int32 layer) noexcept {
    const Vec2 size = geometry.size;
    const float length = horizontal ? size.x : size.y;
    PaintBox box;
    box.layer = layer;
    box.color = start;
    box.endColor = end;
    box.gradientAxis = start == end ? GradientAxis::None
                       : horizontal ? GradientAxis::Horizontal
                                    : GradientAxis::Vertical;
    const Vec2 offset = horizontal ? Vec2{from * length, 0} : Vec2{0, from * length};
    const Vec2 extent =
        horizontal ? Vec2{(to - from) * length, size.y} : Vec2{size.x, (to - from) * length};
    box.geometry = geometry.MakeChild(extent, {1, 0, 0, 1, offset.x, offset.y}, {}, {});
    if (radius != Vec4{}) {
        box.roundedBox = true;
        box.roundedSize = size;
        box.cornerRadius = radius;
        box.uvStart = horizontal ? Vec2{from, 0} : Vec2{0, from};
        box.uvEnd = horizontal ? Vec2{to, 1} : Vec2{1, to};
    }

    return list.TryAddBox(box);
}

constexpr float HalfSection = 0.5f;

} // namespace

ColorBlock::ColorBlock(Allocator& allocator) noexcept : Element(allocator) {
}

Result<void> ColorBlock::SetColor(LinearColor color) noexcept {
    if (!color.IsFinite()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (color != color_) {
        color_ = color;
        InvalidatePaint();
    }

    return Result<void>::Success();
}

LinearColor ColorBlock::GetColor() const noexcept {
    return color_;
}

void ColorBlock::SetColorIsHsv(bool hsv) noexcept {
    hsv_ = hsv;
    InvalidatePaint();
}

void ColorBlock::SetShowAlphaBackground(bool show) noexcept {
    showAlphaBackground_ = show;
    InvalidatePaint();
}

void ColorBlock::SetUseSrgb(bool useSrgb) noexcept {
    useSrgb_ = useSrgb;
    InvalidatePaint();
}

void ColorBlock::SetAlphaMode(ColorBlockAlphaMode mode) noexcept {
    alphaMode_ = mode;
    InvalidatePaint();
}

Result<void> ColorBlock::SetCornerRadius(Vec4 radius) noexcept {
    if (!radius.IsFinite() || radius.x < 0 || radius.y < 0 || radius.z < 0 || radius.w < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    cornerRadius_ = radius;
    InvalidatePaint();
    return Result<void>::Success();
}

Vec4 ColorBlock::GetCornerRadius() const noexcept {
    return cornerRadius_;
}

Result<void> ColorBlock::SetSize(Vec2 size) noexcept {
    if (!size.IsFinite() || size.x < 0 || size.y < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    size_ = size;
    InvalidateLayout();
    return Result<void>::Success();
}

void ColorBlock::SetOnPressed(Delegate<void(const PointerEvent&)>&& callback) noexcept {
    pressed_ = Move(callback);
}

LinearColor ColorBlock::DisplayedColor() const noexcept {
    return hsv_ ? HsvToLinearColor(color_) : color_;
}

Vec2 ColorBlock::ComputeDesiredSize(float) const noexcept {
    return size_;
}

Result<void> ColorBlock::PaintSection(PaintList& list, int32 layer, float from, float to,
                                      LinearColor rgb, bool ignoreAlpha) const noexcept {
    const Geometry& geometry = GetGeometry();
    const bool horizontal = geometry.size.x >= geometry.size.y;
    const float alpha = ignoreAlpha ? 1.0f : rgb.a;
    const float peak = math::Max(rgb.r, math::Max(rgb.g, rgb.b));
    if (peak <= 1.0f) {
        const LinearColor color = ColorForDisplay({rgb.r, rgb.g, rgb.b, alpha}, useSrgb_);
        return AddSegment(list, geometry, horizontal, from, to, color, color, cornerRadius_, layer);
    }

    // HDR: 양 끝은 정규화색, 가운데는 1로 자른 원색(알파 min(1, A·max) — UE MakeSection 125–154행).
    const LinearColor edge =
        ColorForDisplay({rgb.r / peak, rgb.g / peak, rgb.b / peak, alpha}, useSrgb_);
    const LinearColor middle =
        ColorForDisplay({math::Min(rgb.r, 1.0f), math::Min(rgb.g, 1.0f), math::Min(rgb.b, 1.0f),
                         math::Min(1.0f, alpha * peak)},
                        useSrgb_);
    const float center = (from + to) * HalfSection;
    auto added =
        AddSegment(list, geometry, horizontal, from, center, edge, middle, cornerRadius_, layer);
    if (added) {
        added =
            AddSegment(list, geometry, horizontal, center, to, middle, edge, cornerRadius_, layer);
    }

    return added;
}

Result<void> ColorBlock::OnPaint(PaintList& list, int32 layer) const noexcept {
    const Geometry& geometry = GetGeometry();
    if (!(geometry.size.x > 0) || !(geometry.size.y > 0)) {
        return Result<void>::Success();
    }

    const LinearColor rgb = DisplayedColor();
    if (showAlphaBackground_ && rgb.a < 1.0f && alphaMode_ != ColorBlockAlphaMode::Ignore) {
        auto checker = PaintCheckerboard(list, geometry, cornerRadius_, layer);
        if (!checker) {
            return checker;
        }
    }

    switch (alphaMode_) {
    case ColorBlockAlphaMode::Separate: {
        auto first = PaintSection(list, layer, 0.0f, HalfSection, rgb, false);
        if (!first) {
            return first;
        }

        return PaintSection(list, layer, HalfSection, 1.0f, rgb, true);
    }
    case ColorBlockAlphaMode::SeparateReverse: {
        auto first = PaintSection(list, layer, 0.0f, HalfSection, rgb, true);
        if (!first) {
            return first;
        }

        return PaintSection(list, layer, HalfSection, 1.0f, rgb, false);
    }
    case ColorBlockAlphaMode::Ignore:
        return PaintSection(list, layer, 0.0f, 1.0f, rgb, true);
    case ColorBlockAlphaMode::Combined:
    default:
        return PaintSection(list, layer, 0.0f, 1.0f, rgb, false);
    }
}

PointerReply ColorBlock::OnPointerEvent(const PointerEvent& event) noexcept {
    if (event.type == PointerEventType::Down && pressed_.IsBound()) {
        pressed_.Execute(event);
        return {.handled = true};
    }

    return Element::OnPointerEvent(event);
}

} // namespace rocks::ui
