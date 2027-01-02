#include <UiWorld/MakeUiMaterialDesc.h>

#include <Material/Material.h>

namespace rocks::ui {

Result<void> MakeUiMaterialDesc(const Material& material, Span<const UiTextureId> textures,
                                UiMaterialDesc& out) noexcept {
    if (textures.Size() != material.referencedTextures.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    out = {};
    out.parameters = material.parameters.View();
    out.artifacts = material.artifacts.View();
    out.formatArtifacts = material.formatArtifacts.View();
    out.referencedTextureCount = static_cast<uint32>(material.referencedTextures.Size());
    out.parameterCollectionCount = static_cast<uint32>(material.parameterCollections.Size());
    out.referencedSparseVolumeTextureCount =
        static_cast<uint32>(material.referencedSparseVolumeTextures.Size());
    out.virtualTextureCount = static_cast<uint32>(material.referencedVirtualTextures.Size());
    out.textures = textures;
    return Result<void>::Success();
}

Result<void> MakeUiMaterialDesc(const render::RenderMaterialDesc& material,
                                Span<const UiTextureId> textures, UiMaterialDesc& out) noexcept {
    if (textures.Size() != material.referencedTextureCount) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    out = {};
    out.parameters = material.parameters;
    out.artifacts = material.artifacts;
    out.formatArtifacts = material.formatArtifacts;
    out.referencedTextureCount = material.referencedTextureCount;
    out.parameterCollectionCount = material.parameterCollectionCount;
    out.parameterCollections = material.parameterCollections;
    out.referencedSparseVolumeTextureCount = material.referencedSparseVolumeTextureCount;
    out.virtualTextureCount = static_cast<uint32>(material.virtualTextures.Size());
    out.textures = textures;
    return Result<void>::Success();
}

} // namespace rocks::ui
