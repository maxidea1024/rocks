#include <Renderer/PostMaterials.h>

// 후처리 머티리얼의 장치 없는 규칙이다(Docs/Design/Renderer 51.9.6절 PP6c).
namespace rocks::render {

namespace {

bool PostMaterialBefore(const PostMaterialItem& left, const PostMaterialItem& right) noexcept {
    if (left.location != right.location) {
        return left.location < right.location;
    }

    return left.priority != right.priority ? left.priority < right.priority
                                           : left.order < right.order;
}

int32 RelativeDivisor(int32 value, int32 input) noexcept {
    if (value >= 0) {
        // 아주 큰 값도 int32를 넘지 않는다(크기는 어차피 1이다).
        const int64 product = static_cast<int64>(input) * (value > 1 ? value : 1);
        constexpr int64 Limit = 1 << 20;
        return static_cast<int32>(product < Limit ? product : Limit);
    }

    const int64 quotient = static_cast<int64>(input) / -static_cast<int64>(value);
    return quotient > 1 ? static_cast<int32>(quotient) : 1;
}

} // namespace

void SortPostMaterials(Span<PostMaterialItem> items) noexcept {
    // 항목은 몇 개뿐이라 삽입 정렬이면 된다.
    for (usize index = 1; index < items.Size(); ++index) {
        const PostMaterialItem item = items[index];
        usize at = index;
        for (; at > 0 && PostMaterialBefore(item, items[at - 1]); --at) {
            items[at] = items[at - 1];
        }

        items[at] = item;
    }
}

Span<const PostMaterialItem> PostMaterialsAt(Span<const PostMaterialItem> sorted,
                                             material::BlendableLocation location) noexcept {
    usize first = 0;
    while (first < sorted.Size() && sorted[first].location != location) {
        ++first;
    }

    usize last = first;
    while (last < sorted.Size() && sorted[last].location == location) {
        ++last;
    }

    usize count = last - first;
    if (location == material::BlendableLocation::ReplacingTonemapper && count > 1) {
        count = 1;
    }

    return Span<const PostMaterialItem>(sorted.Data() + first, count);
}

bool PostMaterialBlends(BlendMode mode, bool outputAlpha,
                        const ViewPostMaterialSettings& settings) noexcept {
    return outputAlpha && settings.blendModes && mode != BlendMode::Opaque &&
           mode != BlendMode::Masked;
}

graphics::ColorTargetBlend PostMaterialBlend(BlendMode mode) noexcept {
    using graphics::BlendFactor;
    constexpr graphics::ColorWriteMask Rgb = graphics::ColorWriteMask::Red |
                                             graphics::ColorWriteMask::Green |
                                             graphics::ColorWriteMask::Blue;
    graphics::ColorTargetBlend blend;
    switch (mode) {
    case BlendMode::Translucent:
    // 후처리는 색 투과를 회색으로 다룬다(UE PostProcessMaterial.cpp GetMaterialBlendState).
    case BlendMode::TranslucentColoredTransmittance:
        blend.enable = true;
        blend.sourceColor = BlendFactor::SourceAlpha;
        blend.destinationColor = BlendFactor::InverseSourceAlpha;
        blend.sourceAlpha = BlendFactor::Zero;
        blend.destinationAlpha = BlendFactor::One;
        blend.writeMask = Rgb;
        break;
    case BlendMode::Additive:
        blend.enable = true;
        blend.sourceColor = BlendFactor::One;
        blend.destinationColor = BlendFactor::One;
        blend.sourceAlpha = BlendFactor::Zero;
        blend.destinationAlpha = BlendFactor::One;
        blend.writeMask = Rgb;
        break;
    case BlendMode::Modulate:
        blend.enable = true;
        blend.sourceColor = BlendFactor::DestinationColor;
        blend.destinationColor = BlendFactor::Zero;
        blend.sourceAlpha = BlendFactor::Zero;
        blend.destinationAlpha = BlendFactor::One;
        blend.writeMask = Rgb;
        break;
    case BlendMode::AlphaComposite:
        blend.enable = true;
        blend.sourceColor = BlendFactor::One;
        blend.destinationColor = BlendFactor::InverseSourceAlpha;
        blend.sourceAlpha = BlendFactor::One;
        blend.destinationAlpha = BlendFactor::InverseSourceAlpha;
        break;
    case BlendMode::AlphaHoldout:
        blend.enable = true;
        blend.sourceColor = BlendFactor::Zero;
        blend.destinationColor = BlendFactor::InverseSourceAlpha;
        blend.sourceAlpha = BlendFactor::Zero;
        blend.destinationAlpha = BlendFactor::InverseSourceAlpha;
        break;
    default:
        break;
    }

    return blend;
}

uint32 PostMaterialStencilMask(material::StencilCompare compare) noexcept {
    switch (compare) {
    case material::StencilCompare::Less:
        return PostMaterialStencilLess;
    case material::StencilCompare::LessEqual:
        return PostMaterialStencilLess | PostMaterialStencilEqual;
    case material::StencilCompare::Greater:
        return PostMaterialStencilGreater;
    case material::StencilCompare::GreaterEqual:
        return PostMaterialStencilGreater | PostMaterialStencilEqual;
    case material::StencilCompare::Equal:
        return PostMaterialStencilEqual;
    case material::StencilCompare::NotEqual:
        return PostMaterialStencilLess | PostMaterialStencilGreater;
    case material::StencilCompare::Never:
        return 0;
    case material::StencilCompare::Always:
        break;
    }

    return PostMaterialStencilEqual | PostMaterialStencilLess | PostMaterialStencilGreater;
}

bool PostMaterialStencilPasses(material::StencilCompare compare, uint8 reference,
                               uint8 stored) noexcept {
    const uint32 relation = reference == stored  ? PostMaterialStencilEqual
                            : reference < stored ? PostMaterialStencilLess
                                                 : PostMaterialStencilGreater;
    return (relation & PostMaterialStencilMask(compare)) != 0;
}

Name ResolveUserSceneTextureName(Name name,
                                 Span<const RenderUserSceneTextureOverride> overrides) noexcept {
    for (const RenderUserSceneTextureOverride& item : overrides) {
        if (item.key == name) {
            return item.value;
        }
    }

    return name;
}

IntVec2 UserSceneTextureDivisor(IntVec2 value, const IntVec2* relativeTo) noexcept {
    if (relativeTo == nullptr) {
        return IntVec2(value.x > 1 ? value.x : 1, value.y > 1 ? value.y : 1);
    }

    return IntVec2(RelativeDivisor(value.x, relativeTo->x),
                   RelativeDivisor(value.y, relativeTo->y));
}

IntVec2 UserSceneTextureSize(IntVec2 renderSize, IntVec2 divisor) noexcept {
    const auto divide = [](int32 size, int32 by) noexcept {
        const int64 rounded = (static_cast<int64>(size) + by - 1) / by;
        return rounded > 1 ? static_cast<int32>(rounded) : 1;
    };
    return IntVec2(divide(renderSize.x, divisor.x), divide(renderSize.y, divisor.y));
}

void PostMaterialSlotConstants(const PostMaterialRect& rect, shader::ShaderFloat4& region,
                               shader::ShaderFloat4& extent) noexcept {
    const bool valid = rect.size.x > 0 && rect.size.y > 0 && rect.extent.x > 0 && rect.extent.y > 0;
    const PostMaterialRect used =
        valid ? rect : PostMaterialRect{IntVec2(0, 0), IntVec2(1, 1), IntVec2(1, 1)};
    region = {static_cast<float>(used.min.x), static_cast<float>(used.min.y),
              static_cast<float>(used.size.x), static_cast<float>(used.size.y)};
    extent = {static_cast<float>(used.extent.x), static_cast<float>(used.extent.y),
              1.0f / static_cast<float>(used.extent.x), 1.0f / static_cast<float>(used.extent.y)};
}

} // namespace rocks::render
