#include <MaterialCook/MaterialTextureKind.h>
#include <Texture/RenderTargetTexture.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>

namespace rocks {

namespace {

material::IrTextureKind KindOfDimension(TextureDimension dimension) noexcept {
    switch (dimension) {
    case TextureDimension::Texture2D:
        return material::IrTextureKind::Texture2D;
    case TextureDimension::TextureCube:
        return material::IrTextureKind::TextureCube;
    case TextureDimension::Texture2DArray:
        return material::IrTextureKind::Texture2DArray;
    case TextureDimension::TextureCubeArray:
        return material::IrTextureKind::TextureCubeArray;
    case TextureDimension::Volume:
        return material::IrTextureKind::Texture3D;
    }

    return material::IrTextureKind::None;
}

} // namespace

bool MaterialTextureKindOf(const TypeLease& type, material::IrTextureKind& out) noexcept {
    if (type.IsA(TypeIdOf<Texture2D>())) {
        out = material::IrTextureKind::Texture2D;
    } else if (type.IsA(TypeIdOf<TextureCube>())) {
        out = material::IrTextureKind::TextureCube;
    } else if (type.IsA(TypeIdOf<Texture2DArray>())) {
        out = material::IrTextureKind::Texture2DArray;
    } else if (type.IsA(TypeIdOf<TextureCubeArray>())) {
        out = material::IrTextureKind::TextureCubeArray;
    } else if (type.IsA(TypeIdOf<VolumeTexture>())) {
        out = material::IrTextureKind::Texture3D;
    } else if (TextureDimension dimension = TextureDimension::Texture2D;
               RenderTargetDimensionOf(type, dimension)) {
        out = KindOfDimension(dimension);
    } else {
        return false;
    }

    return true;
}

} // namespace rocks
