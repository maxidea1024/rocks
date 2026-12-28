#include <Renderer/RendererGpu.h>

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Result.h>
#include <Graphics/Device.h>
#include <MaterialSchema/MaterialTextureKind.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/RendererLog.h>

#include "RendererMaterialDraw.h"

namespace rocks::render {

RenderHandle
RendererGpu::DefaultMaterialTexture(material::MaterialTextureKind kind) const noexcept {
    switch (kind) {
    case material::MaterialTextureKind::Texture2D:
    case material::MaterialTextureKind::External:
        return systemTextures_.white2D;
    case material::MaterialTextureKind::TextureCube:
        return systemTextures_.whiteCube;
    case material::MaterialTextureKind::Texture2DArray:
        return systemTextures_.black2DArray;
    case material::MaterialTextureKind::TextureCubeArray:
        return systemTextures_.blackCubeArray;
    case material::MaterialTextureKind::Texture3D:
        return systemTextures_.black3D;
    case material::MaterialTextureKind::None:
    case material::MaterialTextureKind::SparseVolumeTexture:
    case material::MaterialTextureKind::RuntimeVirtualTexture:
        break;
    }

    return RenderHandle{};
}

Result<GraphTexture> RendererGpu::ImportMaterialTexture(graphics::Device& device,
                                                        const RenderHandleTable& handles,
                                                        RenderGraph& graph,
                                                        Array<ImportedTexture>& importedTextures,
                                                        const MaterialGpu& material, usize slot,
                                                        RenderHandle handle) const noexcept {
    const material::MaterialTextureKind kind = material.textureKinds[slot];
    if (!handle.IsNull()) {
        auto found =
            ImportTextureForMaterial(device, handles, graph, importedTextures, handle, kind);
        if (!found) {
            return Result<GraphTexture>::Failure(found.Error());
        }

        if (found.Value().rejected == nullptr) {
            return Result<GraphTexture>::Success(found.Value().texture);
        }

        if (!material.textureMismatchReported) {
            material.textureMismatchReported = true;
            Log::Error(LogRenderer,
                       "Material {Index}.{Generation} cannot read the texture of slot {Slot} "
                       "(texture kind {Kind}): {Reason}; the default texture of the kind is used",
                       material.id.slot.index, material.id.slot.generation, slot,
                       static_cast<uint32>(kind), found.Value().rejected);
        }
    }

    const RenderHandle fallback = DefaultMaterialTexture(kind);
    if (fallback.IsNull()) {
        return Result<GraphTexture>::Failure(ErrorCode::Unsupported);
    }

    return ImportTextureOnce(device, handles, graph, importedTextures, fallback);
}

Result<const MaterialDraw*> RendererGpu::RecordMaterialDraw(
    graphics::Device& device, const RenderHandleTable& handles, RenderGraph& graph,
    const MaterialGpu& material, const MaterialPassShaders& shaders, GraphPassAccesses& accesses,
    Array<ImportedTexture>& importedTextures, Array<GraphTexture>& declared) noexcept {
    using Out = Result<const MaterialDraw*>;
    auto draw = graph.Arena().TryNew<MaterialDraw>();
    auto textures = graph.Arena().TryNewArray<MaterialTextureBinding>(
        material.textures.Size() * MaterialStageCount * MaterialTextureBindingsPerSlot + 1);
    auto sparseVolumes = graph.Arena().TryNewArray<MaterialSparseVolumeBinding>(
        material.sparseVolumeSlots.Size() * MaterialStageCount + 1);
    if (!draw || !textures || !sparseVolumes) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    const graphics::ResourceAccess access = shaders.compute ? graphics::ResourceAccess::SrvCompute
                                                            : graphics::ResourceAccess::SrvGraphics;
    uint32 textureCount = 0;
    for (usize slot = 0; slot < material.textures.Size(); ++slot) {
        // SVT slot은 아래 AppendMaterialSparseVolumeBindings가 묶는다(48.10절 4).
        if (material.textures[slot].IsNull()) {
            continue;
        }

        auto texture = ImportMaterialTexture(device, handles, graph, importedTextures, material,
                                             slot, material.textures[slot]);
        if (!texture) {
            return Out::Failure(texture.Error());
        }

        bool seen = false;
        for (const GraphTexture& entry : declared) {
            seen = seen || entry == texture.Value();
        }

        if (!seen) {
            accesses.Texture(texture.Value(), access);
            if (auto pushed = declared.TryPushBack(texture.Value()); !pushed) {
                return Out::Failure(pushed.Error());
            }
        }

        for (uint32 stage = 0; stage < MaterialStageCount; ++stage) {
            const uint32 bindSlot = shaders.textureSlots[slot * MaterialStageCount + stage];
            if (bindSlot != NoMaterialBindingSlot) {
                textures.Value()[textureCount++] = MaterialTextureBinding{
                    MaterialBindStage(shaders.compute, stage), bindSlot, texture.Value()};
            }
        }
    }

    uint32 sparseVolumeCount = 0;
    if (auto appended = AppendMaterialSparseVolumeBindings(
            graph, accesses, access, material, shaders, 0, textures.Value().Data(), textureCount,
            sparseVolumes.Value().Data(), sparseVolumeCount, &declared);
        !appended) {
        return Out::Failure(appended.Error());
    }

    MaterialDraw& bound = *draw.Value();
    bound.compute = shaders.compute;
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
    return Out::Success(draw.Value());
}

} // namespace rocks::render
