#include "RendererMaterialDraw.h"

#include <Graphics/Device.h>
#include <MaterialSchema/MaterialBindingNames.h>
#include <RenderBase/ShaderSet.h>
#include <Renderer/RendererSettings.h>

// 머티리얼 메시 pass의 그리기 묶기 도구다(RendererMaterialDraw.h).
namespace rocks::render {

graphics::PipelineBindingNames MeshPassBindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[InstanceDataSlot] = "sceneResources_instanceData";
    names.bufferViews[InstanceIndicesSlot] = "sceneResources_instanceIndices";
    names.bufferViews[ForwardLightDataSlot] = "forwardLight_lightData";
    names.bufferViews[ForwardLightGridSlot] = "forwardLight_lightGrid";
    names.bufferViews[SkinDataSlot] = "sceneResources_skinData";
    names.bufferViews[MorphDeltasSlot] = "sceneResources_morphDeltas";
    names.bufferViews[ClothVerticesSlot] = "sceneResources_clothVertices";
    names.bufferViews[TerrainDataSlot] = "sceneResources_terrainData";
    return names;
}

// 머티리얼 pass에서 따로 묶는 자원인가(ShaderResourceMap 밖 — 23.5절 개정 33).
bool IsMaterialResource(const shader::ShaderBindingResource& resource) noexcept {
    const StringView name = resource.name;
    const StringView prefix = material::MaterialTexturePrefix;
    const bool texture = name.ByteCount() >= prefix.ByteCount() &&
                         StringView(name.Data(), prefix.ByteCount()) == prefix;
    return texture || name == material::SharedWrapSamplerName ||
           name == material::SharedClampSamplerName;
}

bool IsTerrainHeightmapResource(const shader::ShaderBindingResource& resource) noexcept {
    const StringView name = resource.name;
    return name == TerrainHeightmapName || name == TerrainHeightmapSamplerName;
}

bool IsMeshPassExternalResource(const shader::ShaderBindingResource& resource) noexcept {
    return IsMaterialResource(resource) || IsTerrainHeightmapResource(resource);
}

uint32 SlotOrNone(Result<uint32> slot) noexcept {
    return slot ? slot.Value() : NoMaterialBindingSlot;
}

TerrainBindingSlots FindTerrainBindingSlots(const shader::ShaderBindingLayout& vertex,
                                            const shader::ShaderBindingLayout& pixel) noexcept {
    static_assert(NoTerrainBindingSlot == NoMaterialBindingSlot,
                  "terrain and material binding slots share the none marker");
    static_assert(TerrainBindingStageCount == MaterialStageCount,
                  "terrain binding stages follow the material stages");
    const shader::ShaderBindingLayout* stages[TerrainBindingStageCount] = {&vertex, &pixel};
    TerrainBindingSlots slots;
    for (uint32 stage = 0; stage < TerrainBindingStageCount; ++stage) {
        slots.textures[stage] =
            SlotOrNone(graphics::FindTextureSlot(*stages[stage], TerrainHeightmapName));
        slots.samplers[stage] =
            SlotOrNone(graphics::FindSamplerSlot(*stages[stage], TerrainHeightmapSamplerName));
    }

    return slots;
}

// 머티리얼 상수·텍스처·공유 샘플러를 묶는다. 공유 샘플러 값 묶기가 실패하면 거짓이다(그 그리기는
// 건너뛴다).
bool BindMaterial(GraphPassContext& pass, const MaterialDraw& material) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    static constexpr graphics::AddressMode WrapAddress = graphics::AddressMode::Wrap;
    static constexpr graphics::AddressMode ClampAddress = graphics::AddressMode::Clamp;
    const graphics::SamplerDesc wrap = MaterialSharedSamplerDesc(WrapAddress);
    const graphics::SamplerDesc clamp = MaterialSharedSamplerDesc(ClampAddress);
    for (uint32 stage = 0; stage < MaterialStageCount; ++stage) {
        if (material.constantSlots[stage] != NoMaterialBindingSlot) {
            commands.SetConstantBuffer(MaterialStages[stage], material.constantSlots[stage],
                                       material.constants);
        }

        if (material.sharedWrapSlots[stage] != NoMaterialBindingSlot &&
            !commands.SetSampler(MaterialStages[stage], material.sharedWrapSlots[stage], &wrap)) {
            return false;
        }

        if (material.sharedClampSlots[stage] != NoMaterialBindingSlot &&
            !commands.SetSampler(MaterialStages[stage], material.sharedClampSlots[stage], &clamp)) {
            return false;
        }
    }

    for (uint32 index = 0; index < material.textureCount; ++index) {
        const MaterialTextureBinding& binding = material.textures[index];
        commands.SetTexture(binding.stage, binding.slot, pass.Texture(binding.texture));
    }

    return true;
}

Result<GraphBuffer> ImportBufferOnce(RenderGraph& graph, Array<ImportedBuffer>& imported,
                                     RenderHandle handle, const char* name) noexcept {
    for (const ImportedBuffer& entry : imported) {
        if (entry.handle == handle) {
            return Result<GraphBuffer>::Success(entry.buffer);
        }
    }

    auto buffer = graph.ImportBuffer(handle, name);
    if (!buffer) {
        return buffer;
    }

    if (auto pushed = imported.TryPushBack(ImportedBuffer{handle, buffer.Value()}); !pushed) {
        return Result<GraphBuffer>::Failure(pushed.Error());
    }

    return buffer;
}

Result<GraphTexture> ImportTextureOnce(graphics::Device& device, const RenderHandleTable& handles,
                                       RenderGraph& graph, Array<ImportedTexture>& imported,
                                       RenderHandle handle) noexcept {
    for (const ImportedTexture& entry : imported) {
        if (entry.handle == handle) {
            return Result<GraphTexture>::Success(entry.texture);
        }
    }

    auto resource = handles.Texture(handle);
    if (!resource) {
        return Result<GraphTexture>::Failure(resource.Error());
    }

    GraphImportOptions options;
    auto shape = device.GetTextureSubresources(resource.Value());
    if (shape) {
        options.mipLevels = shape.Value().mipLevels;
        options.slices = shape.Value().slices;
    } else if (shape.Error() != ErrorCode::Unsupported) {
        return Result<GraphTexture>::Failure(shape.Error());
    }

    auto texture = graph.ImportTexture(handle, "MaterialTexture", options);
    if (!texture) {
        return texture;
    }

    if (auto pushed = imported.TryPushBack(ImportedTexture{handle, texture.Value()}); !pushed) {
        return Result<GraphTexture>::Failure(pushed.Error());
    }

    return texture;
}

} // namespace rocks::render
