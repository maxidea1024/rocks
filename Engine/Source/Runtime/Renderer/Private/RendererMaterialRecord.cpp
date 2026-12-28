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
    Array<ImportedTexture>& importedTextures, Array<GraphTexture>& declared,
    const StaticLightingTextures& staticLighting) noexcept {
    MaterialDrawOverrides overrides;
    overrides.staticLighting = staticLighting;
    const char* failedStep = nullptr;
    auto draw = BuildMaterialDraw(device, handles, graph, importedTextures, declared, accesses,
                                  material, shaders, failedStep, overrides);
    return draw ? Result<const MaterialDraw*>::Success(draw.Value())
                : Result<const MaterialDraw*>::Failure(draw.Error());
}

Result<MaterialDraw*> RendererGpu::BuildMaterialDraw(
    graphics::Device& device, const RenderHandleTable& handles, RenderGraph& graph,
    Array<ImportedTexture>& importedTextures, Array<GraphTexture>& declared,
    GraphPassAccesses& accesses, const MaterialGpu& material, const MaterialPassShaders& shaders,
    const char*& failedStep, const MaterialDrawOverrides& overrides) noexcept {
    auto drawMaterial = graph.Arena().TryNew<MaterialDraw>();
    auto bindings = graph.Arena().TryNewArray<MaterialTextureBinding>(
        material.textures.Size() * MaterialStageCount * MaterialTextureBindingsPerSlot + 1 +
        StaticLightingTextureCount);
    auto sparseBindings = graph.Arena().TryNewArray<MaterialSparseVolumeBinding>(
        material.sparseVolumeSlots.Size() * MaterialStageCount + 1);
    if (!drawMaterial || !bindings || !sparseBindings) {
        failedStep = "frame arena";
        return Result<MaterialDraw*>::Failure(ErrorCode::OutOfMemory);
    }

    const graphics::ResourceAccess access = shaders.compute ? graphics::ResourceAccess::SrvCompute
                                                            : graphics::ResourceAccess::SrvGraphics;
    // import한 텍스처 가운데 처음 보는 것만 이 pass의 SRV로 선언한다.
    const auto declareTexture = [&](Result<GraphTexture> texture,
                                    const char* step) noexcept -> Result<GraphTexture> {
        if (!texture) {
            failedStep = step;
            return texture;
        }

        for (const GraphTexture& entry : declared) {
            if (entry == texture.Value()) {
                return texture;
            }
        }

        accesses.Texture(texture.Value(), access);
        if (auto pushed = declared.TryPushBack(texture.Value()); !pushed) {
            failedStep = "frame arena";
            return Result<GraphTexture>::Failure(pushed.Error());
        }

        return texture;
    };

    uint32 textureBindings = 0;
    for (usize slot = 0; slot < material.textures.Size(); ++slot) {
        // SVT slot은 아래 AppendMaterialSparseVolumeBindings가 묶는다(48.10절 4).
        if (material.textureKinds[slot] == material::MaterialTextureKind::SparseVolumeTexture) {
            continue;
        }

        RenderHandle textureHandle = material.textures[slot];
        for (const RenderMaterialTextureOverride& entry : overrides.textures) {
            if (entry.parameter == material.textureParameters[slot]) {
                textureHandle = RenderHandle{entry.texture.slot};
            }
        }

        auto texture =
            declareTexture(ImportMaterialTexture(device, handles, graph, importedTextures, material,
                                                 slot, textureHandle),
                           "texture import");
        if (!texture) {
            return Result<MaterialDraw*>::Failure(texture.Error());
        }

        for (uint32 stage = 0; stage < MaterialStageCount; ++stage) {
            const uint32 bindSlot = shaders.textureSlots[slot * MaterialStageCount + stage];
            if (bindSlot != NoMaterialBindingSlot) {
                bindings.Value()[textureBindings++] = MaterialTextureBinding{
                    MaterialBindStage(shaders.compute, stage), bindSlot, texture.Value()};
            }
        }
    }

    // 메시 pass는 SVT 프레임 0이다(48.10절 4).
    uint32 sparseVolumeBindings = 0;
    if (auto appended = AppendMaterialSparseVolumeBindings(
            graph, accesses, access, material, shaders, 0, bindings.Value().Data(), textureBindings,
            sparseBindings.Value().Data(), sparseVolumeBindings, &declared);
        !appended) {
        failedStep = "sparse volume texture bindings";
        return Result<MaterialDraw*>::Failure(appended.Error());
    }

    // 정적 조명 정책의 셰이더가 읽는 텍스처만 자리가 있다(30.6.4절 RS7e1·30.6.10절 RS7e4c).
    for (uint32 index = 0; index < StaticLightingTextureCount; ++index) {
        const uint32 slot = shaders.staticLightingSlots.textures[index];
        const bool lightmap = index < LightmapTextureCount;
        const RenderHandle handle =
            lightmap ? overrides.staticLighting.lightmap[index] : RenderHandle{};
        const GraphTexture volume =
            index == VolumeLightmapStackTexture     ? overrides.staticLighting.volume.stack
            : index == VolumeLightmapAmbientTexture ? overrides.staticLighting.volume.ambient
                                                    : GraphTexture{};
        if (slot == NoMaterialBindingSlot || (lightmap ? handle.IsNull() : volume.IsNull())) {
            continue;
        }

        auto texture = declareTexture(
            lightmap ? ImportTextureOnce(device, handles, graph, importedTextures, handle)
                     : Result<GraphTexture>::Success(volume),
            "lightmap atlas import");
        if (!texture) {
            return Result<MaterialDraw*>::Failure(texture.Error());
        }

        bindings.Value()[textureBindings++] =
            MaterialTextureBinding{graphics::ShaderStage::Pixel, slot, texture.Value()};
    }

    MaterialDraw& bound = *drawMaterial.Value();
    bound.compute = shaders.compute;
    bound.slotMap = shaders.slotMap;
    bound.resourceMap = shaders.resourceMap.Get();
    bound.constants = overrides.constants.IsNull() ? material.constants : overrides.constants;
    for (uint32 stage = 0; stage < MaterialStageCount; ++stage) {
        bound.constantSlots[stage] = shaders.constantSlots[stage];
        bound.sharedWrapSlots[stage] = shaders.sharedWrapSlots[stage];
        bound.sharedClampSlots[stage] = shaders.sharedClampSlots[stage];
    }

    bound.textures = bindings.Value().Data();
    bound.textureCount = textureBindings;
    bound.sparseVolumes = sparseBindings.Value().Data();
    bound.sparseVolumeCount = sparseVolumeBindings;
    bound.staticLightingSlots = shaders.staticLightingSlots;
    return Result<MaterialDraw*>::Success(drawMaterial.Value());
}

} // namespace rocks::render
