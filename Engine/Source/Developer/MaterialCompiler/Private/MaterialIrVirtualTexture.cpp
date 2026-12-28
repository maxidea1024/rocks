#include <MaterialCompiler/MaterialIrVirtualTexture.h>

namespace rocks::material {

namespace {

constexpr IrVirtualTextureLayers NoVirtualTextureLayer{};
constexpr IrVirtualTextureLayers FirstVirtualTextureLayer{{0, 0}, 1};
constexpr IrVirtualTextureLayers SecondVirtualTextureLayer{{1, 0}, 1};
constexpr IrVirtualTextureLayers ThirdVirtualTextureLayer{{2, 0}, 1};

struct VirtualTexturePropertyFacts {
    uint8 components;
    float empty[MaxIrComponents];
};

// IrVirtualTextureProperty 순서다.
constexpr VirtualTexturePropertyFacts VirtualTextureProperties[] = {
    {3, {0.0f, 0.0f, 0.0f, 0.0f}}, {1, {0.5f, 0.0f, 0.0f, 0.0f}}, {1, {0.5f, 0.0f, 0.0f, 0.0f}},
    {3, {0.0f, 0.0f, 1.0f, 0.0f}}, {1, {0.0f, 0.0f, 0.0f, 0.0f}}, {1, {1.0f, 0.0f, 0.0f, 0.0f}},
    {1, {0.0f, 0.0f, 0.0f, 0.0f}}, {4, {0.0f, 0.0f, 0.0f, 0.0f}}};
static_assert(sizeof(VirtualTextureProperties) / sizeof(VirtualTextureProperties[0]) ==
                  IrVirtualTexturePropertyCount,
              "every virtual texture property needs its facts");

const VirtualTexturePropertyFacts& PropertyFacts(IrVirtualTextureProperty property) noexcept {
    const uint32 index = static_cast<uint32>(property);
    return VirtualTextureProperties[index < IrVirtualTexturePropertyCount ? index : 0];
}

} // namespace

IrVirtualTextureLayers VirtualTextureLayersOf(rocks::VirtualTextureContent content,
                                              IrVirtualTextureProperty property) noexcept {
    using Content = rocks::VirtualTextureContent;
    using Property = IrVirtualTextureProperty;
    const bool hasMask = content == Content::BaseColorNormalSpecularMaskYCoCg;
    const bool isYCoCg = content == Content::BaseColorNormalSpecularYCoCg || hasMask;
    const bool hasSpecular = content == Content::BaseColorNormalSpecular || isYCoCg;
    const bool hasNormal = content == Content::BaseColorNormalRoughness || hasSpecular;
    const IrVirtualTextureLayers& packed =
        isYCoCg ? ThirdVirtualTextureLayer : SecondVirtualTextureLayer;
    switch (property) {
    case Property::BaseColor:
        return content == Content::BaseColor || hasNormal ? FirstVirtualTextureLayer
                                                          : NoVirtualTextureLayer;
    case Property::Specular:
        return hasSpecular ? packed : NoVirtualTextureLayer;
    case Property::Roughness:
        return hasNormal ? packed : NoVirtualTextureLayer;
    case Property::Normal:
        if (isYCoCg) {
            return IrVirtualTextureLayers{{1, 2}, 2};
        }

        if (content == Content::BaseColorNormalSpecular) {
            return IrVirtualTextureLayers{{0, 1}, 2};
        }

        return hasNormal ? SecondVirtualTextureLayer : NoVirtualTextureLayer;
    case Property::WorldHeight:
        return content == Content::WorldHeight ? FirstVirtualTextureLayer : NoVirtualTextureLayer;
    case Property::Mask:
        return hasMask ? ThirdVirtualTextureLayer : NoVirtualTextureLayer;
    case Property::Displacement:
        return content == Content::Displacement ? FirstVirtualTextureLayer : NoVirtualTextureLayer;
    case Property::Mask4:
        return content == Content::Mask4 ? FirstVirtualTextureLayer : NoVirtualTextureLayer;
    }

    return NoVirtualTextureLayer;
}

IrType VirtualTexturePropertyType(IrVirtualTextureProperty property) noexcept {
    return IrFloat(PropertyFacts(property).components);
}

Span<const float> VirtualTextureEmptyValue(IrVirtualTextureProperty property) noexcept {
    const VirtualTexturePropertyFacts& facts = PropertyFacts(property);
    return Span<const float>(facts.empty, facts.components);
}

} // namespace rocks::material
