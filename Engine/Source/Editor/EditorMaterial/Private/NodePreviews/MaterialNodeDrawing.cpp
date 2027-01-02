#include "MaterialNodeDrawing.h"

#include "MaterialNodePreviewBundles.h"
#include "MaterialNodeTextures.h"

#include <Core/Move.h>
#include <Material/MaterialReferenceTables.h>
#include <MaterialCook/MaterialCookReference.h>
#include <MaterialCook/MaterialCookSources.h>
#include <MaterialCook/MaterialTranslationPrepared.h>
#include <MaterialRuntime/MaterialRuntime.h>
#include <MaterialSchema/MaterialCollectionSignature.h>
#include <MaterialSchema/MaterialTextureKind.h>
#include <UiCore/Rendering/UiMaterial.h>
#include <UiCore/Rendering/UiRenderer.h>
#include <UiFramework/Materials/MaterialBrush.h>

namespace rocks::editor {

MaterialNodeDrawing::MaterialNodeDrawing(Allocator& allocator, MaterialNodePreview&& built) noexcept
    : preview(Move(built)), textures(allocator), collections(allocator),
      collectionValues(allocator) {
}

Result<void> MaterialNodeDrawing::Hold(const MaterialTranslationPrepared& prepared,
                                       Span<const AssetId> added, MaterialNodeTextures& held,
                                       MaterialNodePreviewBundles& bundles) noexcept {
    const MaterialReferenceTables& references = prepared.References();
    sparseVolumeTextureCount = static_cast<uint32>(references.sparseVolumeTextures.Size());
    virtualTextureCount = static_cast<uint32>(references.virtualTextures.Size());
    if (auto sized = textures.TryResize(references.textures.Size() + added.Size()); !sized) {
        return sized;
    }

    if (auto filled = FillCollections(prepared); !filled) {
        return filled;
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

Result<void>
MaterialNodeDrawing::FillCollections(const MaterialTranslationPrepared& prepared) noexcept {
    const MaterialCookSources& sources = prepared.Sources();
    for (const ObjectHandle object : prepared.References().collections) {
        material::MaterialCollectionValues collection;
        for (const MaterialCookReference& reference : sources.References()) {
            const material::MaterialCollectionLayout* const layout =
                reference.object == object ? sources.FindCollection(reference.asset.value)
                                           : nullptr;
            if (layout == nullptr) {
                continue;
            }

            collection.collection = reference.asset;
            collection.layout =
                material::MaterialCollectionSignature(layout->entries, layout->vectors);
            // 모두 쌓은 뒤에 자리를 잡는다. 지금은 수만 뜻이 있다.
            collection.values = sources.CollectionValues(reference.asset.value);
            if (auto copied = collectionValues.TryAppend(collection.values); !copied) {
                return copied;
            }

            break;
        }

        if (auto added = collections.TryPushBack(collection); !added) {
            return added;
        }
    }

    usize first = 0;
    for (material::MaterialCollectionValues& collection : collections) {
        const usize count = collection.values.Size();
        collection.values = collectionValues.View().Slice(first, count);
        first += count;
    }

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
    desc.parameterCollectionCount = static_cast<uint32>(collections.Size());
    desc.parameterCollections = collections.View();
    desc.referencedSparseVolumeTextureCount = sparseVolumeTextureCount;
    desc.virtualTextureCount = virtualTextureCount;
    desc.textures = ids.View();
    desc.freezeTime = freezeTime;
    return ui::MaterialBrush::TryCreate(renderer, desc, allocator);
}

} // namespace rocks::editor
