#include <Renderer/RendererGpu.h>

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Graphics/Device.h>
#include <RenderGraph/RenderGraph.h>

#include "RendererMaterialDraw.h"

namespace rocks::render {

Result<const MaterialDraw*> RendererGpu::RecordMaterialDraw(
    graphics::Device& device, const RenderHandleTable& handles, RenderGraph& graph,
    const MaterialGpu& material, const MaterialPassShaders& shaders, GraphPassAccesses& accesses,
    Array<ImportedTexture>& importedTextures, Array<GraphTexture>& declared,
    const StaticLightingTextures& staticLighting) noexcept {
    using Out = Result<const MaterialDraw*>;
    auto draw = graph.Arena().TryNew<MaterialDraw>();
    auto textures = graph.Arena().TryNewArray<MaterialTextureBinding>(
        material.textures.Size() * MaterialStageCount * MaterialTextureBindingsPerSlot + 1 +
        StaticLightingTextureCount);
    auto sparseVolumes = graph.Arena().TryNewArray<MaterialSparseVolumeBinding>(
        material.sparseVolumeSlots.Size() * MaterialStageCount + 1);
    if (!draw || !textures || !sparseVolumes) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    const auto declare = [&](GraphTexture texture) noexcept -> Result<void> {
        for (const GraphTexture& entry : declared) {
            if (entry == texture) {
                return Result<void>::Success();
            }
        }

        accesses.Texture(texture, graphics::ResourceAccess::SrvGraphics);
        return declared.TryPushBack(texture);
    };
    uint32 textureCount = 0;
    for (usize slot = 0; slot < material.textures.Size(); ++slot) {
        // SVT slot은 아래 AppendMaterialSparseVolumeBindings가 묶는다(48.10절 4).
        if (material.textures[slot].IsNull()) {
            continue;
        }

        auto texture =
            ImportTextureOnce(device, handles, graph, importedTextures, material.textures[slot]);
        if (!texture) {
            return Out::Failure(texture.Error());
        }

        if (auto added = declare(texture.Value()); !added) {
            return Out::Failure(added.Error());
        }

        for (uint32 stage = 0; stage < MaterialStageCount; ++stage) {
            const uint32 bindSlot = shaders.textureSlots[slot * MaterialStageCount + stage];
            if (bindSlot != NoMaterialBindingSlot) {
                textures.Value()[textureCount++] =
                    MaterialTextureBinding{MaterialStages[stage], bindSlot, texture.Value()};
            }
        }
    }

    uint32 sparseVolumeCount = 0;
    if (auto appended = AppendMaterialSparseVolumeBindings(
            graph, accesses, graphics::ResourceAccess::SrvGraphics, material, shaders, 0,
            textures.Value().Data(), textureCount, sparseVolumes.Value().Data(), sparseVolumeCount,
            &declared);
        !appended) {
        return Out::Failure(appended.Error());
    }

    GraphTexture staticTextures[StaticLightingTextureCount];
    staticTextures[VolumeLightmapStackTexture] = staticLighting.volume.stack;
    staticTextures[VolumeLightmapAmbientTexture] = staticLighting.volume.ambient;
    for (uint32 index = 0; index < StaticLightingTextureCount; ++index) {
        const uint32 slot = shaders.staticLightingSlots.textures[index];
        if (slot == NoMaterialBindingSlot) {
            continue;
        }

        if (index < LightmapTextureCount && !staticLighting.lightmap[index].IsNull()) {
            auto imported = ImportTextureOnce(device, handles, graph, importedTextures,
                                              staticLighting.lightmap[index]);
            if (!imported) {
                return Out::Failure(imported.Error());
            }

            staticTextures[index] = imported.Value();
        }

        const GraphTexture texture = staticTextures[index];
        if (texture.IsNull()) {
            continue;
        }

        if (auto added = declare(texture); !added) {
            return Out::Failure(added.Error());
        }

        textures.Value()[textureCount++] =
            MaterialTextureBinding{graphics::ShaderStage::Pixel, slot, texture};
    }

    MaterialDraw& bound = *draw.Value();
    bound.slotMap = shaders.slotMap;
    bound.resourceMap = shaders.resourceMap.Get();
    bound.constants = material.constants;
    for (uint32 stage = 0; stage < MaterialStageCount; ++stage) {
        bound.constantSlots[stage] = shaders.constantSlots[stage];
        bound.sharedWrapSlots[stage] = shaders.sharedWrapSlots[stage];
        bound.sharedClampSlots[stage] = shaders.sharedClampSlots[stage];
    }

    bound.textures = textures.Value().Data();
    bound.textureCount = textureCount;
    bound.sparseVolumes = sparseVolumes.Value().Data();
    bound.sparseVolumeCount = sparseVolumeCount;
    bound.staticLightingSlots = shaders.staticLightingSlots;
    return Out::Success(draw.Value());
}

} // namespace rocks::render
