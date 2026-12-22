#include <MaterialCook/MaterialTextureKind.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>

namespace rocks {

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
    } else {
        return false;
    }

    return true;
}

} // namespace rocks
