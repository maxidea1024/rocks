#include "MaterialTextureScales.h"

#include <MaterialSchema/MaterialArtifact.h>
#include <MaterialSchema/MaterialReferenceIndex.h>
#include <MaterialSchema/MaterialTextureSampleScale.h>

// 머티리얼이 텍스처를 읽는 배율이다(Docs/Design/TextureStreaming 5.7.6절 5)).
namespace rocks {

namespace {

// slot이 지금 읽는 텍스처의 칸 번호다. 없으면 NoMaterialReference다.
uint32 TextureOfSlot(const material::MaterialTextureSlot& slot,
                     const render::RenderMaterialDesc& desc) noexcept {
    uint32 texture = slot.texture;
    if (slot.parameter != material::NoMaterialReference) {
        texture = slot.parameter < desc.parameters.Size() ? desc.parameters[slot.parameter].texture
                                                          : material::NoMaterialReference;
    }

    return texture < desc.referencedTextureCount ? texture : material::NoMaterialReference;
}

Result<void> AddTextureScale(Array<MaterialTextureScale>& scales,
                             const MaterialTextureScale& added) noexcept {
    for (MaterialTextureScale& known : scales) {
        if (known.texture == added.texture && known.uvChannel == added.uvChannel) {
            known.scale = added.scale < known.scale ? added.scale : known.scale;
            return Result<void>::Success();
        }
    }

    return scales.TryPushBack(added);
}

} // namespace

Result<void> BuildMaterialTextureScales(const render::RenderMaterialDesc& desc,
                                        Array<MaterialTextureScale>& out) noexcept {
    out.Clear();
    for (const material::MaterialArtifact& artifact : desc.artifacts) {
        for (const material::MaterialTextureSample& sample : artifact.textureSamples) {
            // sparse volume texture의 번호는 다른 표의 것이다.
            if (sample.kind == material::MaterialTextureSampleKind::NotSampled ||
                sample.texture >= artifact.textures.Size() ||
                artifact.textures[sample.texture].kind ==
                    material::MaterialTextureKind::SparseVolumeTexture) {
                continue;
            }

            MaterialTextureScale scale;
            scale.texture = TextureOfSlot(artifact.textures[sample.texture], desc);
            scale.uvChannel = sample.uvChannel;
            scale.scale =
                material::MaterialTextureSampleScale(sample, artifact.textureSampleFactors.View(),
                                                     artifact.parameters.View(), desc.parameters);
            if (scale.texture == material::NoMaterialReference) {
                continue;
            }

            if (auto added = AddTextureScale(out, scale); !added) {
                out.Clear();
                return added;
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
