#include "MaterialTextureScales.h"

#include "MaterialSlotTexture.h"

#include <MaterialSchema/MaterialArtifact.h>
#include <MaterialSchema/MaterialReferenceIndex.h>
#include <MaterialSchema/MaterialTextureSampleScale.h>

// 머티리얼이 텍스처를 읽는 배율이다(Docs/Design/TextureStreaming 5.7.6절 5)).
namespace rocks {

namespace {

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
            scale.texture = MaterialSlotTexture(artifact.textures[sample.texture], desc);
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
