#include "SceneMaterialParent.h"

namespace rocks {

namespace {

template <typename T>
Result<void> Replace(Array<T>& to, Span<const T> from) noexcept {
    to.Clear();
    return to.TryAppend(from);
}

} // namespace

SceneMaterialParent::SceneMaterialParent(Allocator& allocator) noexcept
    : subsurfaceProfiles_(allocator), toonProfiles_(allocator), sparseVolumeTextures_(allocator),
      userSceneTextures_(allocator) {
}

Result<void> SceneMaterialParent::Assign(const render::RenderMaterialDesc& desc) noexcept {
    if (auto copied = Replace(subsurfaceProfiles_, desc.subsurfaceProfiles); !copied) {
        return copied;
    }

    if (auto copied = Replace(toonProfiles_, desc.toonProfiles); !copied) {
        return copied;
    }

    if (auto copied = Replace(sparseVolumeTextures_, desc.sparseVolumeTextures); !copied) {
        return copied;
    }

    if (auto copied = Replace(userSceneTextures_, desc.userSceneTextureOverrides); !copied) {
        return copied;
    }

    subsurfaceProfileOverride_ = desc.subsurfaceProfileOverride;
    toonProfileOverride_ = desc.toonProfileOverride;
    hasPostProcess_ = desc.postProcess != nullptr;
    if (hasPostProcess_) {
        postProcess_ = *desc.postProcess;
    }

    sceneColorTextureName_ = desc.sceneColorTextureName;
    maxWorldPositionOffset_ = desc.maxWorldPositionOffset;
    return Result<void>::Success();
}

void SceneMaterialParent::Fill(render::RenderMaterialDesc& desc) const noexcept {
    desc.subsurfaceProfiles = subsurfaceProfiles_.View();
    desc.subsurfaceProfileCount = static_cast<uint32>(subsurfaceProfiles_.Size());
    desc.subsurfaceProfileOverride = subsurfaceProfileOverride_;
    desc.toonProfiles = toonProfiles_.View();
    desc.toonProfileCount = static_cast<uint32>(toonProfiles_.Size());
    desc.toonProfileOverride = toonProfileOverride_;
    desc.sparseVolumeTextures = sparseVolumeTextures_.View();
    desc.referencedSparseVolumeTextureCount = static_cast<uint32>(sparseVolumeTextures_.Size());
    desc.postProcess = hasPostProcess_ ? &postProcess_ : nullptr;
    desc.userSceneTextureOverrides = userSceneTextures_.View();
    desc.sceneColorTextureName = sceneColorTextureName_;
    desc.maxWorldPositionOffset = maxWorldPositionOffset_;
}

} // namespace rocks
