#include "RendererMaterialDraw.h"

#include <Core/Diagnostics/Log.h>
#include <Graphics/Device.h>
#include <GraphicsTypes/PixelFormat.h>
#include <MaterialSchema/MaterialBindingNames.h>
#include <MaterialSchema/MaterialTextureFit.h>
#include <RenderBase/ComputePipelineState.h>
#include <RenderBase/ShaderSet.h>
#include <Renderer/RendererLog.h>
#include <Renderer/RendererSettings.h>
#include <RendererShaders/PolyteShaderParameters.h>
#include <RendererShaders/PolyteShaderParameters.shaderparams.h>
#include <RendererShaders/PolyteShaderTypes.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <RendererShaders/VirtualShadowShaderParameters.h>
#include <RendererShaders/VirtualShadowShaderParameters.shaderparams.h>
#include <RendererShaders/VirtualShadowShaderTypes.h>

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
    names.bufferViews[HeterogeneousVolumeShadowAvsmSlot] = HeterogeneousVolumeShadowAvsmName;
    names.bufferViews[TerrainDataSlot] = "sceneResources_terrainData";
    names.bufferViews[ParticleDataSlot] = "sceneResources_particleData";
    names.bufferViews[RadiaTranslucencySlot] = "forwardLight_radiaTranslucency";
    names.bufferViews[RadiaTranslucencyProbeTableSlot] = "forwardLight_radiaWorldProbeTable";
    names.bufferViews[RadiaTranslucencyProbeCellsSlot] = "forwardLight_radiaWorldProbeCells";
    names.bufferViews[InstanceGroupsSlot] = "sceneResources_instanceGroups";
    names.bufferViews[InstanceCustomDataSlot] = "sceneResources_instanceCustomData";
    names.writableTextures[VirtualTextureFeedbackSlot] = VirtualTextureFeedbackBoardName;
    names.bufferViews[LightmapTexelMarksSlot] = "lightmapTexelMarks";
    names.bufferViews[VirtualShadowPagesSlot] = "forwardLight_virtualShadowPages";
    return names;
}

graphics::PipelineBindingNames ShadowMaterialBindingNames() noexcept {
    graphics::PipelineBindingNames names = MeshPassBindingNames();
    names.bufferViews[VirtualShadowMapsSlot] = VirtualShadowMapsName;
    names.bufferViews[VirtualShadowTableSlot] = VirtualShadowTableName;
    names.writableTextures[VirtualShadowDepthsSlot] = VirtualShadowDepthsName;
    return names;
}

graphics::PipelineBindingNames PolyteMeshPassBindingNames() noexcept {
    graphics::PipelineBindingNames names = ShadowMaterialBindingNames();
    names.bufferViews[PolytePagesSlot] = "polytePages";
    names.bufferViews[PolyteVisibleSlot] = "polyteVisibleRead";
    names.bufferViews[PolyteBinStateSlot] = "polyteBinStateRead";
    names.bufferViews[PolyteTileListSlot] = "polyteTileListRead";
    names.bufferViews[PolyteSectionsSlot] = PolyteSectionsName;
    names.bufferViews[PolyteTessellationReadSlot] = PolyteTessellationReadName;
    names.bufferViews[PolyteDisplacementSlot] = PolyteDisplacementName;
    names.bufferViews[PolytePatchTableSlot] = PolytePatchTableName;
    names.bufferViews[PolyteAttachmentsSlot] = PolyteAttachmentsName;
    // 다층 저장의 base pass는 이 자리를 자기 이미지로 바꾼다.
    names.writableTextures[0] = PolyteVisibilityName;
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
    return IsMaterialResource(resource) || IsTerrainHeightmapResource(resource) ||
           IsStaticLightingResource(resource);
}

bool IsStaticLightingResource(const shader::ShaderBindingResource& resource) noexcept {
    const StringView name = resource.name;
    for (uint32 index = 0; index < StaticLightingTextureCount; ++index) {
        if (name == StaticLightingTextureNames[index] ||
            name == StaticLightingSamplerNames[index]) {
            return true;
        }
    }

    return false;
}

bool IsShadowMaterialExternalResource(const shader::ShaderBindingResource& resource) noexcept {
    return IsMeshPassExternalResource(resource) ||
           resource.structId ==
               shader::ShaderParameterLayoutOf<VirtualShadowDrawParameters>().structId;
}

bool IsPolyteMeshPassExternalResource(const shader::ShaderBindingResource& resource) noexcept {
    return IsMeshPassExternalResource(resource) ||
           resource.structId ==
               shader::ShaderParameterLayoutOf<PolyteSurfaceParameters>().structId ||
           resource.structId ==
               shader::ShaderParameterLayoutOf<PolyteMaterialRasterParameters>().structId ||
           resource.structId ==
               shader::ShaderParameterLayoutOf<PolyteMaterialComputeParameters>().structId ||
           resource.structId ==
               shader::ShaderParameterLayoutOf<PolyteClusterListParameters>().structId;
}

namespace {

// 셰이더가 하나도 쓰지 않는 지도는 null로 바꾼다.
Result<UniquePtr<ShaderResourceMap>> KeepUsedMap(Allocator& allocator,
                                                 Result<ShaderResourceMap>&& map) noexcept {
    using Out = Result<UniquePtr<ShaderResourceMap>>;
    if (!map) {
        return Out::Failure(map.Error());
    }

    bool used = false;
    for (usize index = 0; index < map.Value().Table().Size(); ++index) {
        used = used || !map.Value().PlacementsOf(index).IsEmpty();
    }

    if (!used) {
        return Out::Success(UniquePtr<ShaderResourceMap>());
    }

    return UniquePtr<ShaderResourceMap>::TryMake(allocator, Move(map.Value()));
}

bool IsAnyResource(const shader::ShaderBindingResource&) noexcept {
    return true;
}

} // namespace

Result<UniquePtr<ShaderResourceMap>>
BuildPassResourceMap(Allocator& allocator, const shader::ShaderParameterLayout& layout,
                     Span<const shader::ShaderBindingLayout* const> stages,
                     const graphics::PipelineBindingNames& names, const char** reason) noexcept {
    return KeepUsedMap(allocator, ShaderResourceMap::Build(allocator, layout, stages, names, reason,
                                                           &IsAnyResource));
}

Result<UniquePtr<ShaderResourceMap>>
BuildComputePassResourceMap(Allocator& allocator, const shader::ShaderParameterLayout& layout,
                            const shader::ShaderBindingLayout& stage,
                            const char** reason) noexcept {
    return KeepUsedMap(allocator, ShaderResourceMap::BuildCompute(allocator, layout, &stage, reason,
                                                                  &IsAnyResource));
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

Result<void> FindMaterialOutputSlots(const shader::ShaderBindingLayout& layout,
                                     Span<const char* const> outputs, Span<uint32> slots) noexcept {
    for (uint32& slot : slots) {
        slot = NoMaterialBindingSlot;
    }

    auto names = ComputeBindingNames(layout);
    if (!names) {
        return Result<void>::Failure(names.Error());
    }

    for (uint32 slot = 0; slot < graphics::MaxPipelineNamedSlots; ++slot) {
        const StringView buffer = names.Value().writableBuffers[slot];
        const StringView name = !buffer.IsEmpty() ? buffer : names.Value().writableTextures[slot];
        if (name.IsEmpty()) {
            continue;
        }

        bool known = false;
        for (usize output = 0; output < outputs.Size() && !known; ++output) {
            known = name == outputs[output];
            if (known) {
                slots[output] = slot;
            }
        }

        if (!known) {
            Log::Error(LogRenderer,
                       "Renderer material compute shader writes {Resource}, which its pass does "
                       "not bind",
                       name);
            return Result<void>::Failure(ErrorCode::NotFound);
        }
    }

    return Result<void>::Success();
}

void BindMaterialOutput(GraphPassContext& pass, const MaterialDraw& material, uint32 output,
                        GraphBufferView view) noexcept {
    if (!view.IsNull() && material.outputSlots[output] != NoMaterialBindingSlot) {
        pass.Commands().SetWritableBufferView(material.outputSlots[output], pass.View(view));
    }
}

void BindMaterialOutput(GraphPassContext& pass, const MaterialDraw& material, uint32 output,
                        GraphTextureView view) noexcept {
    if (!view.IsNull() && material.outputSlots[output] != NoMaterialBindingSlot) {
        pass.Commands().SetWritableTexture(material.outputSlots[output], pass.View(view));
    }
}

// 머티리얼 상수·파라미터 컬렉션·텍스처·공유 샘플러를 묶는다. 공유 샘플러 값 묶기가 실패하거나
// 셰이더가 읽는 컬렉션의 버퍼가 없으면 거짓이다(그 그리기는
// 건너뛴다).
bool BindMaterial(GraphPassContext& pass, const MaterialDraw& material) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    static constexpr graphics::AddressMode WrapAddress = graphics::AddressMode::Wrap;
    static constexpr graphics::AddressMode ClampAddress = graphics::AddressMode::Clamp;
    const graphics::SamplerDesc wrap = MaterialSharedSamplerDesc(WrapAddress);
    const graphics::SamplerDesc clamp = MaterialSharedSamplerDesc(ClampAddress);
    // 준 샘플러는 다음 그리기에도 남는다(CommandContext::SetSampler). 라이트맵의 clamp 샘플러가
    // 머티리얼 텍스처에 남으면 반복하는 텍스처가 가장자리 색으로 늘어난다.
    for (usize place = 0; place < material.textureSamplerSlots.Size(); ++place) {
        const uint32 stage = static_cast<uint32>(place % MaterialStageCount);
        const uint32 slot = material.textureSamplerSlots[place];
        if (slot != NoMaterialBindingSlot &&
            !commands.SetSampler(MaterialBindStage(material.compute, stage), slot, nullptr)) {
            return false;
        }
    }

    for (uint32 stage = 0; stage < MaterialStageCount; ++stage) {
        const graphics::ShaderStage bindStage = MaterialBindStage(material.compute, stage);
        if (material.constantSlots[stage] != NoMaterialBindingSlot) {
            commands.SetConstantBuffer(bindStage, material.constantSlots[stage],
                                       material.constants);
        }

        for (uint32 index = 0; index < material::MaxMaterialCollections; ++index) {
            const uint32 slot = material.collectionSlots[index][stage];
            if (slot == NoMaterialBindingSlot) {
                continue;
            }

            // 셰이더가 읽는데 값이 없으면 앞 그리기의 버퍼가 남아 있다.
            if (material.collections[index].IsNull()) {
                return false;
            }

            commands.SetConstantBuffer(bindStage, slot, material.collections[index]);
        }

        if (material.sharedWrapSlots[stage] != NoMaterialBindingSlot &&
            !commands.SetSampler(bindStage, material.sharedWrapSlots[stage], &wrap)) {
            return false;
        }

        if (material.sharedClampSlots[stage] != NoMaterialBindingSlot &&
            !commands.SetSampler(bindStage, material.sharedClampSlots[stage], &clamp)) {
            return false;
        }
    }

    for (const uint32 slot : material.staticLightingSlots.samplers) {
        const graphics::SamplerDesc sampler = StaticLightingSamplerDesc();
        if (slot != NoMaterialBindingSlot &&
            !commands.SetSampler(graphics::ShaderStage::Pixel, slot, &sampler)) {
            return false;
        }
    }

    if (material.feedbackConstantsSlot != NoMaterialBindingSlot) {
        commands.SetWritableTexture(VirtualTextureFeedbackSlot, pass.View(material.feedbackBoard));
        commands.SetConstantBuffer(graphics::ShaderStage::Pixel, material.feedbackConstantsSlot,
                                   pass.Constants(material.feedbackConstants));
    }

    for (uint32 index = 0; index < material.textureCount; ++index) {
        const MaterialTextureBinding& binding = material.textures[index];
        commands.SetTexture(binding.stage, binding.slot, pass.Texture(binding.texture));
    }

    const graphics::SamplerDesc tile = SparseVolumeTileSamplerDesc();
    for (uint32 index = 0; index < material.pagedTextureCount; ++index) {
        const MaterialPagedTextureBinding& binding = material.pagedTextures[index];
        if (binding.tileASamplerSlot != NoMaterialBindingSlot &&
            !commands.SetSampler(binding.stage, binding.tileASamplerSlot, &tile)) {
            return false;
        }

        if (binding.tileBSamplerSlot != NoMaterialBindingSlot &&
            !commands.SetSampler(binding.stage, binding.tileBSamplerSlot, &tile)) {
            return false;
        }

        if (binding.uniformsSlot != NoMaterialBindingSlot) {
            commands.SetConstantBuffer(binding.stage, binding.uniformsSlot,
                                       pass.Constants(binding.uniforms));
        }
    }

    return true;
}

void FindMaterialSparseVolumeSlots(const shader::ShaderBindingLayout& layout, uint32 slot,
                                   uint32* out) noexcept {
    char name[material::MaterialTextureNameBytes];
    out[MaterialSparseVolumeTileASlot] = SlotOrNone(graphics::FindTextureSlot(
        layout, material::MaterialTextureName(slot, material::SparseVolumeTileASuffix, name)));
    out[MaterialSparseVolumeTileBSlot] = SlotOrNone(graphics::FindTextureSlot(
        layout, material::MaterialTextureName(slot, material::SparseVolumeTileBSuffix, name)));
    out[MaterialSparseVolumeTileASamplerSlot] = SlotOrNone(graphics::FindSamplerSlot(
        layout,
        material::MaterialTextureName(slot, material::SparseVolumeTileASamplerSuffix, name)));
    out[MaterialSparseVolumeTileBSamplerSlot] = SlotOrNone(graphics::FindSamplerSlot(
        layout,
        material::MaterialTextureName(slot, material::SparseVolumeTileBSamplerSuffix, name)));
    out[MaterialSparseVolumeUniformsSlot] = SlotOrNone(graphics::FindConstantBufferSlot(
        layout, material::MaterialTextureName(slot, material::SparseVolumeUniformsSuffix, name)));
}

void FindMaterialVirtualTextureSlots(const shader::ShaderBindingLayout& layout, uint32 slot,
                                     uint32* out) noexcept {
    static_assert(sizeof(material::VirtualTextureLayerSuffixes) /
                          sizeof(material::VirtualTextureLayerSuffixes[0]) ==
                      VirtualTextureMaxLayers,
                  "the material source names every layer of a pool");
    char name[material::MaterialTextureNameBytes];
    for (uint32 layer = 0; layer < VirtualTextureMaxLayers; ++layer) {
        out[layer] = SlotOrNone(graphics::FindTextureSlot(
            layout, material::MaterialTextureName(
                        slot, material::VirtualTextureLayerSuffixes[layer], name)));
    }

    out[MaterialVirtualTextureConstantsSlot] = SlotOrNone(graphics::FindConstantBufferSlot(
        layout, material::MaterialTextureName(slot, material::VirtualTextureUniformsSuffix, name)));
}

graphics::SamplerDesc SparseVolumeTileSamplerDesc() noexcept {
    graphics::SamplerDesc desc;
    desc.filter = graphics::Filter::Bilinear;
    desc.addressU = graphics::AddressMode::Clamp;
    desc.addressV = graphics::AddressMode::Clamp;
    desc.addressW = graphics::AddressMode::Clamp;
    return desc;
}

graphics::SamplerDesc StaticLightingSamplerDesc() noexcept {
    graphics::SamplerDesc desc;
    desc.filter = graphics::Filter::Trilinear;
    desc.addressU = graphics::AddressMode::Clamp;
    desc.addressV = graphics::AddressMode::Clamp;
    desc.addressW = graphics::AddressMode::Clamp;
    return desc;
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

Result<SettingTexture> ImportSettingTexture(graphics::Device& device,
                                            const RenderHandleTable& handles, RenderGraph& graph,
                                            ImportedTextures& imported,
                                            RenderTextureRef texture) noexcept {
    using ResultType = Result<SettingTexture>;
    SettingTexture result;
    const RenderHandle handle{texture.slot};
    auto state = handles.State(handle);
    auto resource = handles.Texture(handle);
    if (!state || state.Value() != RenderResourceState::Ready || !resource) {
        result.reason = "is not a ready texture";
        return ResultType::Success(result);
    }

    if (auto shape = device.GetTextureSubresources(resource.Value()); shape) {
        if (shape.Value().slices != 1) {
            result.reason = "is not a 2D texture";
            return ResultType::Success(result);
        }

        result.size = IntVec2(static_cast<int32>(shape.Value().width),
                              static_cast<int32>(shape.Value().height));
        result.mips = shape.Value().mipLevels;
    }

    auto importedTexture = ImportTextureOnce(device, handles, graph, imported, handle);
    if (!importedTexture) {
        return ResultType::Failure(importedTexture.Error());
    }

    result.texture = importedTexture.Value();
    return ResultType::Success(result);
}

namespace {

// handle을 import한 줄을 찾거나 새로 더해 그 번호를 낸다.
Result<ImportedTexture*> FindOrImportTexture(graphics::Device& device,
                                             const RenderHandleTable& handles, RenderGraph& graph,
                                             ImportedTextures& imported,
                                             RenderHandle handle) noexcept {
    if (ImportedTexture* const found = imported.Find(handle); found != nullptr) {
        return Result<ImportedTexture*>::Success(found);
    }

    auto resource = handles.Texture(handle);
    if (!resource) {
        return Result<ImportedTexture*>::Failure(resource.Error());
    }

    GraphImportOptions options;
    auto shape = device.GetTextureSubresources(resource.Value());
    if (shape) {
        options.mipLevels = shape.Value().mipLevels;
        options.slices = shape.Value().slices;
    } else if (shape.Error() != ErrorCode::Unsupported) {
        return Result<ImportedTexture*>::Failure(shape.Error());
    }

    auto texture = graph.ImportTexture(handle, "MaterialTexture", options);
    if (!texture) {
        return Result<ImportedTexture*>::Failure(texture.Error());
    }

    ImportedTexture row;
    row.handle = handle;
    row.texture = texture.Value();
    return imported.Add(row);
}

// 머티리얼 자리 kind에 묶을 수 없는 까닭이다(묶을 수 있으면 null).
const char* MaterialTextureRejection(const graphics::TextureViewInfo& view,
                                     material::MaterialTextureKind kind) noexcept {
    if (!material::MaterialTextureFits(kind, view.dimension)) {
        return "its dimension differs from the texture kind of the shader";
    }

    if (view.sampleCount != 1) {
        return "it is multisampled";
    }

    if (!view.sampled || view.access != graphics::ViewAccess::Read) {
        return "it has no shader resource view";
    }

    if (graphics::SampledShaderType(view.format) != graphics::PixelShaderType::Float) {
        return "its format does not read as float values";
    }

    if (view.comparison) {
        return "its sampler is a comparison sampler";
    }

    return nullptr;
}

} // namespace

Result<GraphTexture> ImportTextureOnce(graphics::Device& device, const RenderHandleTable& handles,
                                       RenderGraph& graph, ImportedTextures& imported,
                                       RenderHandle handle) noexcept {
    auto row = FindOrImportTexture(device, handles, graph, imported, handle);
    return row ? Result<GraphTexture>::Success(row.Value()->texture)
               : Result<GraphTexture>::Failure(row.Error());
}

Result<MaterialTextureImport>
ImportTextureForMaterial(graphics::Device& device, const RenderHandleTable& handles,
                         RenderGraph& graph, ImportedTextures& imported, RenderHandle handle,
                         material::MaterialTextureKind kind) noexcept {
    using ResultType = Result<MaterialTextureImport>;
    auto row = FindOrImportTexture(device, handles, graph, imported, handle);
    if (!row) {
        return ResultType::Failure(row.Error());
    }

    ImportedTexture& found = *row.Value();
    if (!found.viewKnown) {
        auto resource = handles.Texture(handle);
        if (!resource) {
            return ResultType::Failure(resource.Error());
        }

        auto view = device.GetTextureViewInfo(resource.Value());
        if (!view) {
            return ResultType::Failure(view.Error());
        }

        found.view = view.Value();
        found.viewKnown = true;
    }

    MaterialTextureImport result;
    result.rejected = MaterialTextureRejection(found.view, kind);
    if (result.rejected == nullptr) {
        result.texture = found.texture;
    }

    return ResultType::Success(result);
}

} // namespace rocks::render
