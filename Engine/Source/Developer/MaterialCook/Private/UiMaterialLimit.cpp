#include <MaterialCook/UiMaterialLimit.h>

namespace rocks {

UiMaterialLimit FindUiMaterialLimit(const material::MaterialArtifact& artifact) noexcept {
    if (!artifact.collections.IsEmpty()) {
        return UiMaterialLimit::ParameterCollection;
    }

    for (const material::MaterialTextureSlot& slot : artifact.textures) {
        if (slot.kind != material::MaterialTextureKind::Texture2D) {
            return UiMaterialLimit::TextureKind;
        }
    }

    return UiMaterialLimit::None;
}

} // namespace rocks
