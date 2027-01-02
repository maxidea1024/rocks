#include <ToolElements/PropertyGrid/PropertyGridRowIndent.h>

#include <Core/Math/MathUtility.h>
#include <ToolElements/PropertyGrid/PropertyGridConstants.h>
#include <UiCore/PaintList.h>

namespace rocks::ui {

namespace {

constexpr usize DepthTintCount = sizeof(PropertyGridDepthTints) / sizeof(PropertyGridDepthTints[0]);
constexpr uint32 DepthCycle = static_cast<uint32>(DepthTintCount - 1) * 2;
constexpr float ByteScale = 255.0f;
// 띠 그림자 색(UE ArrayDropShadow — 검정 반투명)이다.
constexpr LinearColor IndentShadowColor{0, 0, 0, 0.25f};

} // namespace

LinearColor PropertyGridDepthColor(LinearColor base, uint32 depth) noexcept {
    const uint32 phase = depth % DepthCycle;
    const uint8 delta = PropertyGridDepthTints[phase < DepthTintCount ? phase : DepthCycle - phase];
    if (delta == 0) {
        return base;
    }

    Color encoded = base.ToSRGB();
    const auto add = [delta](uint8 value) noexcept {
        return static_cast<uint8>(math::Min(ByteScale, static_cast<float>(value) + delta));
    };
    encoded.r = add(encoded.r);
    encoded.g = add(encoded.g);
    encoded.b = add(encoded.b);
    LinearColor result = LinearColor::FromSRGB(encoded);
    result.a = base.a;
    return result;
}

PropertyGridRowIndent::PropertyGridRowIndent(Allocator& allocator) noexcept : Element(allocator) {
    SetVisibility(Visibility::HitTestInvisible);
}

void PropertyGridRowIndent::SetDepth(uint32 depth) noexcept {
    if (depth_ != depth) {
        depth_ = depth;
        InvalidateLayout();
    }
}

uint32 PropertyGridRowIndent::Depth() const noexcept {
    return depth_;
}

Result<void> PropertyGridRowIndent::SetLevelWidth(float width) noexcept {
    if (!math::IsFinite(width) || width < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (levelWidth_ != width) {
        levelWidth_ = width;
        InvalidateLayout();
    }

    return Result<void>::Success();
}

float PropertyGridRowIndent::LevelWidth() const noexcept {
    return levelWidth_;
}

void PropertyGridRowIndent::SetContinued(bool continued) noexcept {
    if (continued_ != continued) {
        continued_ = continued;
        InvalidatePaint();
    }
}

bool PropertyGridRowIndent::IsContinued() const noexcept {
    return continued_;
}

Vec2 PropertyGridRowIndent::ComputeDesiredSize(float) const noexcept {
    return {depth_ > 1 ? levelWidth_ * static_cast<float>(depth_ - 1) : 0.0f, 0.0f};
}

Result<void> PropertyGridRowIndent::OnPaint(PaintList& list, int32 layer) const noexcept {
    const Geometry& geometry = GetGeometry();
    const LinearColor panel = list.Theme().Get(ThemeSlot::Panel);
    for (uint32 level = 1; level < depth_; ++level) {
        const float x = levelWidth_ * static_cast<float>(level - 1);
        auto band = list.TryAddBox(
            {geometry.MakeChild({levelWidth_, geometry.size.y}, {1, 0, 0, 1, x, 0}, {}, {}),
             PropertyGridDepthColor(panel, level - 1), layer});
        if (band && !continued_) {
            band = list.TryAddBox({geometry.MakeChild({levelWidth_, PropertyGridIndentShadow},
                                                      {1, 0, 0, 1, x, 0}, {}, {}),
                                   IndentShadowColor, layer});
        }

        if (!band) {
            return band;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::ui
