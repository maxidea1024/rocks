#include <Renderer/RendererGpu.h>

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Result.h>
#include <Graphics/Device.h>
#include <MaterialSchema/MaterialBindingNames.h>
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

bool RendererGpu::MaterialPassShaders::ResetTextureSlots(uint32 textureCount) noexcept {
    const usize places = static_cast<usize>(textureCount) * MaterialStageCount;
    const auto reset = [](Array<uint32>& slots, usize count) noexcept {
        if (!slots.TryResize(count)) {
            return false;
        }

        for (uint32& slot : slots) {
            slot = NoMaterialBindingSlot;
        }

        return true;
    };
    return reset(textureSlots, places) && reset(textureSamplerSlots, places) &&
           reset(sparseVolumeSlots, places * MaterialSparseVolumeSlotsPerStage) &&
           reset(virtualTextureSlots, places * MaterialVirtualTextureSlotsPerStage);
}

void RendererGpu::MaterialPassShaders::FindTextureSlots(const shader::ShaderBindingLayout& layout,
                                                        uint32 stage) noexcept {
    for (usize place = stage; place < textureSlots.Size(); place += MaterialStageCount) {
        const uint32 slot = static_cast<uint32>(place / MaterialStageCount);
        char name[material::MaterialTextureNameBytes];
        textureSlots[place] = SlotOrNone(
            graphics::FindTextureSlot(layout, material::MaterialTextureName(slot, name)));
        textureSamplerSlots[place] = SlotOrNone(graphics::FindSamplerSlot(
            layout, material::MaterialTextureName(slot, material::MaterialSamplerSuffix, name)));
        FindMaterialSparseVolumeSlots(
            layout, slot, &sparseVolumeSlots[place * MaterialSparseVolumeSlotsPerStage]);
        FindMaterialVirtualTextureSlots(
            layout, slot, &virtualTextureSlots[place * MaterialVirtualTextureSlotsPerStage]);
    }
}

void RendererGpu::MaterialPassShaders::FindCollectionSlots(
    const shader::ShaderBindingLayout* layout, uint32 stage) noexcept {
    static_assert(sizeof(material::MaterialCollectionNames) / sizeof(StringView) ==
                      material::MaxMaterialCollections,
                  "every parameter collection of a material has a constant block name");
    for (uint32 index = 0; index < material::MaxMaterialCollections; ++index) {
        collectionSlots[index][stage] =
            layout != nullptr ? SlotOrNone(graphics::FindConstantBufferSlot(
                                    *layout, material::MaterialCollectionNames[index]))
                              : NoMaterialBindingSlot;
    }
}

Result<void> RendererGpu::AppendMaterialPagedTextureBindings(
    RenderGraph& graph, GraphPassAccesses& accesses, graphics::ResourceAccess access,
    const MaterialGpu& material, const MaterialPassShaders& shaders, uint32 frame,
    MaterialTextureBinding* textures, uint32& textureCount,
    MaterialPagedTextureBinding* pagedTextures, uint32& pagedTextureCount,
    Array<GraphTexture>* declared) noexcept {
    if (auto appended = AppendMaterialSparseVolumeBindings(
            graph, accesses, access, material, shaders, frame, textures, textureCount,
            pagedTextures, pagedTextureCount, declared);
        !appended) {
        return appended;
    }

    return AppendMaterialVirtualTextureBindings(graph, accesses, access, material, shaders,
                                                textures, textureCount, pagedTextures,
                                                pagedTextureCount, declared);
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
        MaterialTextureBindingCapacity(material.textures.Size()) + StaticLightingTextureCount);
    auto pagedBindings = graph.Arena().TryNewArray<MaterialPagedTextureBinding>(
        MaterialPagedTextureBindingCapacity(material.textures.Size()));
    if (!drawMaterial || !bindings || !pagedBindings) {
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
        // 페이지로 나뉜 텍스처의 slot은 아래 AppendMaterialPagedTextureBindings가 묶는다(48.10절
        // 4).
        if (material.IsPagedTexture(slot)) {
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
    uint32 pagedTextureBindings = 0;
    if (auto appended = AppendMaterialPagedTextureBindings(
            graph, accesses, access, material, shaders, 0, bindings.Value().Data(), textureBindings,
            pagedBindings.Value().Data(), pagedTextureBindings, &declared);
        !appended) {
        failedStep = "paged texture bindings";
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
    BindMaterialShaders(shaders, material, bound);
    bound.passMap = shaders.passMap.Get();
    if (!overrides.constants.IsNull()) {
        bound.constants = overrides.constants;
    }

    bound.textures = bindings.Value().Data();
    bound.textureCount = textureBindings;
    bound.pagedTextures = pagedBindings.Value().Data();
    bound.pagedTextureCount = pagedTextureBindings;
    bound.staticLightingSlots = shaders.staticLightingSlots;
    if (auto attached = AttachVirtualTextureFeedback(graph, accesses, shaders, declared, bound);
        !attached) {
        failedStep = "virtual texture feedback";
        return Result<MaterialDraw*>::Failure(attached.Error());
    }

    return Result<MaterialDraw*>::Success(drawMaterial.Value());
}

} // namespace rocks::render
