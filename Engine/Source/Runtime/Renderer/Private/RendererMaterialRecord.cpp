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
    return reset(textureSlots, places) &&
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
        FindMaterialSparseVolumeSlots(
            layout, slot, &sparseVolumeSlots[place * MaterialSparseVolumeSlotsPerStage]);
        FindMaterialVirtualTextureSlots(
            layout, slot, &virtualTextureSlots[place * MaterialVirtualTextureSlotsPerStage]);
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
    Array<ImportedTexture>& importedTextures, Array<GraphTexture>& declared) noexcept {
    using Out = Result<const MaterialDraw*>;
    auto draw = graph.Arena().TryNew<MaterialDraw>();
    auto textures = graph.Arena().TryNewArray<MaterialTextureBinding>(
        MaterialTextureBindingCapacity(material.textures.Size()));
    auto pagedTextures = graph.Arena().TryNewArray<MaterialPagedTextureBinding>(
        MaterialPagedTextureBindingCapacity(material.textures.Size()));
    if (!draw || !textures || !pagedTextures) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    const graphics::ResourceAccess access = shaders.compute ? graphics::ResourceAccess::SrvCompute
                                                            : graphics::ResourceAccess::SrvGraphics;
    uint32 textureCount = 0;
    for (usize slot = 0; slot < material.textures.Size(); ++slot) {
        // 페이지로 나뉜 텍스처의 slot은 아래 AppendMaterialPagedTextureBindings가 묶는다(48.10절
        // 4).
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

    uint32 pagedTextureCount = 0;
    if (auto appended = AppendMaterialPagedTextureBindings(
            graph, accesses, access, material, shaders, 0, textures.Value().Data(), textureCount,
            pagedTextures.Value().Data(), pagedTextureCount, &declared);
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
    bound.pagedTextures = pagedTextures.Value().Data();
    bound.pagedTextureCount = pagedTextureCount;
    if (auto attached = AttachVirtualTextureFeedback(graph, accesses, shaders, declared, bound);
        !attached) {
        return Out::Failure(attached.Error());
    }

    return Out::Success(draw.Value());
}

} // namespace rocks::render
