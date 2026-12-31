#include "MaterialNodeDrawing.h"

#include "MaterialNodePreviewBundles.h"
#include "MaterialNodeTextures.h"

#include <Core/Move.h>
#include <Material/MaterialReferenceTables.h>
#include <MaterialCook/MaterialCookReference.h>
#include <MaterialCook/MaterialTranslationPrepared.h>
#include <MaterialRuntime/MaterialRuntime.h>
#include <MaterialSchema/MaterialTextureKind.h>
#include <UiCore/Rendering/UiMaterial.h>
#include <UiCore/Rendering/UiRenderer.h>
#include <UiFramework/Materials/MaterialBrush.h>

namespace rocks::editor {

MaterialNodeDrawing::MaterialNodeDrawing(Allocator& allocator, MaterialNodePreview&& built) noexcept
    : preview(Move(built)), textures(allocator) {
}

Result<void> MaterialNodeDrawing::Hold(const MaterialTranslationPrepared& prepared,
                                       Span<const AssetId> added, MaterialNodeTextures& held,
                                       MaterialNodePreviewBundles& bundles) noexcept {
    const MaterialReferenceTables& references = prepared.References();
    collectionCount = static_cast<uint32>(references.collections.Size());
    sparseVolumeTextureCount = static_cast<uint32>(references.sparseVolumeTextures.Size());
    virtualTextureCount = static_cast<uint32>(references.virtualTextures.Size());
    if (auto sized = textures.TryResize(references.textures.Size() + added.Size()); !sized) {
        return sized;
    }

    const material::MaterialArtifact& artifact = preview.artifacts[0];
    for (usize slot = 0; slot < artifact.textures.Size(); ++slot) {
        // sparse volume texture와 런타임 가상 텍스처의 번호는 다른 표의 것이다.
        if (!material::ReadsReferencedTextures(artifact.textures[slot].kind)) {
            continue;
        }

        const uint32 index =
            material::MaterialTextureReference(artifact, preview.parameters.View(), slot);
        if (index >= textures.Size() || !textures[index].IsNull()) {
            continue;
        }

        if (index >= references.textures.Size()) {
            const AssetId chosen = added[index - references.textures.Size()];
            if (chosen.IsNull()) {
                continue;
            }

            if (auto kept = held.Hold(chosen); !kept) {
                return kept;
            }

            textures[index] = chosen;
            continue;
        }

        for (const MaterialCookReference& reference : prepared.Sources().References()) {
            if (!(reference.object == references.textures[index])) {
                continue;
            }

            if (auto kept = held.Hold(reference.asset); !kept) {
                return kept;
            }

            textures[index] = reference.asset;
            break;
        }
    }

    if (auto shared = bundles.Add(preview.bundle); !shared) {
        return shared;
    }

    holdsBundle = true;
    return Result<void>::Success();
}

void MaterialNodeDrawing::Release(MaterialNodeTextures& held,
                                  MaterialNodePreviewBundles& bundles) noexcept {
    for (AssetId& asset : textures) {
        if (!asset.IsNull()) {
            held.Drop(asset);
            asset = AssetId{};
        }
    }

    if (holdsBundle) {
        bundles.Remove(*preview.bundle);
        holdsBundle = false;
    }
}

MaterialNodeTextureState
MaterialNodeDrawing::TextureState(const MaterialNodeTextures& held) const noexcept {
    bool waits = false;
    for (const AssetId& asset : textures) {
        if (asset.IsNull()) {
            continue;
        }

        const MaterialNodeTextureState state = held.StateOf(asset);
        if (state == MaterialNodeTextureState::Failed) {
            return state;
        }

        waits = waits || state == MaterialNodeTextureState::Waiting;
    }

    return waits ? MaterialNodeTextureState::Waiting : MaterialNodeTextureState::Ready;
}

bool MaterialNodeDrawing::LostTexture(const MaterialNodeTextures& held) const noexcept {
    for (const AssetId& asset : textures) {
        if (!asset.IsNull() && held.Find(asset) == ui::NoUiTexture) {
            return true;
        }
    }

    return false;
}

Result<SharedPtr<ui::MaterialBrush>>
MaterialNodeDrawing::MakeBrush(Allocator& allocator, ui::UiRenderer& renderer,
                               const MaterialNodeTextures& held, bool freezeTime) const noexcept {
    Array<ui::UiTextureId> ids(allocator);
    for (const AssetId& asset : textures) {
        const ui::UiTextureId texture = asset.IsNull() ? ui::NoUiTexture : held.Find(asset);
        if (auto added = ids.TryPushBack(texture); !added) {
            return Result<SharedPtr<ui::MaterialBrush>>::Failure(added.Error());
        }
    }

    ui::UiMaterialDesc desc;
    desc.parameters = preview.parameters.View();
    desc.artifacts = preview.artifacts.View();
    desc.formatArtifacts = preview.formatArtifacts.View();
    desc.referencedTextureCount = static_cast<uint32>(ids.Size());
    desc.parameterCollectionCount = collectionCount;
    desc.referencedSparseVolumeTextureCount = sparseVolumeTextureCount;
    desc.virtualTextureCount = virtualTextureCount;
    desc.textures = ids.View();
    desc.freezeTime = freezeTime;
    return ui::MaterialBrush::TryCreate(renderer, desc, allocator);
}

} // namespace rocks::editor
