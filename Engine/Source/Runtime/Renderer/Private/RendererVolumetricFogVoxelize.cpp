#include <Renderer/RendererGpu.h>

#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Graphics/Device.h>
#include <Platform/Atomics.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/GpuScene.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererLog.h>
#include <Renderer/VolumetricFogVoxelize.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <Shared/VolumetricFogVoxelizeLayout.h>

#include "RendererMaterialDraw.h"
#include "RendererParticleGeometry.h"

// 볼륨 머티리얼 voxel화 pass다(Docs/Design/Renderer 40.5i절 VF5 — UE VolumetricFogVoxelization.cpp
// VoxelizeFogVolumePrimitives). Volume 영역 묶음마다 slice 사각형(instance = 묶음 인스턴스 × 격자
// z)을 atlas 둘에 더해 그린다. 볼륨 안개 MaterialSetup이 atlas를 Load해 매질에 더한다.
//
// 입자(53.13d절 FU13d): sprite는 입자마다 구를 slice로 나눠 sprite 정점으로 그리고, ribbon·mesh는
// UE처럼 물체 bounds 상자 하나로 그린다.
namespace rocks::render {

namespace {

TraceScopeName VolumetricFogVoxelizePassName("Renderer.VolumetricFogVoxelize");
// atlas 형식(RGBA16Float — VBuffer와 같다)과 지우는 값이다.
constexpr graphics::PixelFormat VolumetricFogVoxelFormat = graphics::PixelFormat::RGBA16Float;
constexpr graphics::ClearColor VolumetricFogVoxelClear{0.0f, 0.0f, 0.0f, 0.0f};
// atlas 출력 수((산란, 소멸)·발광)다.
constexpr uint32 VolumetricFogVoxelTargetCount = 2;

static_assert(VOLUMETRIC_FOG_VOXEL_ATLAS_MAX_WIDTH == VolumetricFogVoxelAtlasMaxWidth);
static_assert(VOLUMETRIC_FOG_VOXEL_QUAD_VERTICES == VolumetricFogVoxelQuadVertices);
static_assert(MESH_DRAW_FLAG_OBJECT_ROW == MeshDrawFlagObjectRow);

struct VolumetricFogVoxelizeRecord {
    explicit VolumetricFogVoxelizeRecord(const SharedConstantBindings& source) noexcept
        : bindings(source) {
    }

    graphics::PipelineHandle pipeline;
    const MaterialDraw* material = nullptr;
    SharedConstantBindings bindings;
    const MeshPassParameters* parameters = nullptr;
    MeshDrawConstants draw{};
    graphics::Viewport viewport;
    graphics::ScissorRect scissor;
    uint32 instanceCount = 0;
    // sprite의 index 버퍼(UInt16)와 구간이다. 상자는 null이다(정점 번호만 쓴다).
    GraphBuffer indexBuffer;
    RenderMeshSection section{};
    uint32* failures = nullptr;
};

void ExecuteVolumetricFogVoxelize(GraphPassContext& pass,
                                  const VolumetricFogVoxelizeRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    commands.SetViewport(record.viewport);
    commands.SetScissor(record.scissor);
    commands.SetPipeline(record.pipeline);
    const MaterialDraw& material = *record.material;
    // 실패한 묶기를 남긴다(원인을 모르면 고칠 수 없다).
    const char* failed = nullptr;
    if (!record.bindings.Apply(commands, material.slotMap)) {
        failed = "shared constants";
    } else if (!pass.SetParameters(*material.resourceMap, record.parameters)) {
        failed = "scene resources";
    } else if (!BindMaterial(pass, material)) {
        failed = "material constants or textures";
    } else if (!commands.SetDrawConstants(graphics::DrawConstantBytes(record.draw))) {
        failed = "draw constants";
    }

    if (failed != nullptr) {
        // 틀린 값을 조용히 쓰지 않는다(그래프마다 Error 한 번 — 그 묶음은 더하지 않는다).
        if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
            Log::Error(LogRenderer,
                       "Renderer volumetric fog voxelization could not bind its {What}; the "
                       "volume material is not added",
                       failed);
        }

        return;
    }

    if (record.indexBuffer.IsNull()) {
        commands.Draw(VolumetricFogVoxelQuadVertices, record.instanceCount);
        return;
    }

    commands.SetIndexBuffer(pass.Buffer(record.indexBuffer), graphics::IndexFormat::UInt16, 0);
    commands.DrawIndexed(record.section.indexCount, record.instanceCount,
                         record.section.firstIndex);
}

} // namespace

const char* RendererGpu::PrepareVolumetricFogVoxelizePass(const RenderMaterial& material,
                                                          uint32 textureCount,
                                                          MaterialGpu& entry) noexcept {
    if (!VolumetricFogVoxelizePassNeeded(material.traits)) {
        return nullptr;
    }

    auto vertex =
        shaders_->FindEntry(VolumetricFogVoxelizeVertexType.hash, shader::NoVertexInputType);
    if (!vertex) {
        return "the engine shader set has no VolumetricFogVoxelizeVertex";
    }

    auto pixel = project_->FindMaterialEntry(material.bundleId, VolumetricFogVoxelizePixelType.hash,
                                             shader::NoVertexInputType);
    if (!pixel) {
        return "the volumetric fog voxelization shader is missing from the project shader set";
    }

    if (!OpenMaterialPass(*shaders_, vertex.Value(), *project_, pixel.Value(), textureCount,
                          entry.volumetricFogVoxelize)) {
        return "volumetric fog voxelization binding maps could not be built";
    }

    entry.hasVolumetricFogVoxelize = true;
    // 사용 대상에 PlumeSprite가 없으면 sprite 셰이더가 없다(그릴 때 알린다).
    auto spriteVertex =
        project_->FindMaterialEntry(material.bundleId, VolumetricFogVoxelizeSpriteVertexType.hash,
                                    PlumeSpriteVertexInputName.hash);
    auto spritePixel =
        project_->FindMaterialEntry(material.bundleId, VolumetricFogVoxelizeSpritePixelType.hash,
                                    PlumeSpriteVertexInputName.hash);
    if (!spriteVertex || !spritePixel) {
        return nullptr;
    }

    if (!OpenMaterialPass(*project_, spriteVertex.Value(), *project_, spritePixel.Value(),
                          textureCount, entry.volumetricFogVoxelizeSprite)) {
        return "volumetric fog sprite voxelization binding maps could not be built";
    }

    entry.hasVolumetricFogVoxelizeSprite = true;
    return nullptr;
}

Result<VolumetricFogVoxelTargets> RendererGpu::AddVolumetricFogVoxelizePasses(
    graphics::Device& device, RenderHandleTable& handles, RenderGraph& graph, PipelineCache& cache,
    Array<ImportedTexture>& importedTextures, Array<ImportedBuffer>& importedBuffers,
    const SceneBuffers& buffers, const RenderScene& scene, const GpuScene& gpuScene,
    const MeshPassParameters* sceneParameters, const SharedConstantBindings& bindings,
    const RenderViewResult& view) noexcept {
    using ResultType = Result<VolumetricFogVoxelTargets>;
    const Span<const InstanceBatch> batches = view.volumetricFogVoxelizeBatches.View();
    const IntVec3 grid = view.volumetricFog.grid;
    VolumetricFogVoxelTargets targets;
    const VolumetricFogVoxelAtlas atlas =
        ComputeVolumetricFogVoxelAtlas(grid, VolumetricFogVoxelAtlasMaxWidth);
    if (batches.IsEmpty() || sceneParameters == nullptr || atlas.extent.x <= 0) {
        return ResultType::Success(targets);
    }

    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(atlas.extent.x);
    desc.height = static_cast<uint32>(atlas.extent.y);
    desc.format = VolumetricFogVoxelFormat;
    desc.usage = graphics::TextureUsage::RenderTarget;
    auto scattering = graph.CreateTexture(desc, "VolumetricFogVoxelScattering");
    auto emissive = graph.CreateTexture(desc, "VolumetricFogVoxelEmissive");
    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (!scattering || !emissive || !failures) {
        return ResultType::Failure(ErrorCode::OutOfMemory);
    }

    const uint32 slices = static_cast<uint32>(grid.z);
    bool cleared = false;
    for (const InstanceBatch& batch : batches) {
        MaterialGpu* material = PrepareMaterial(device, batch.material);
        if (material == nullptr || !material->hasVolumetricFogVoxelize) {
            // 준비 실패는 PrepareMaterial이 revision마다 알린다. PS가 없으면 여기서 한 번 알린다.
            if (material != nullptr && !material->volumetricFogVoxelizeFailureReported) {
                material->volumetricFogVoxelizeFailureReported = true;
                Log::Warning(LogRenderer,
                             "Render material {Index}:{Generation} has no volumetric fog "
                             "voxelization shader; its volume is not added to the volumetric fog",
                             batch.material.slot.index, batch.material.slot.generation);
            }

            continue;
        }

        const ParticleDraw* const particle =
            batch.particleDraw == NoParticleDraw
                ? nullptr
                : &renderer_->Particles().Draws()[batch.particleDraw];
        const bool sprite = particle != nullptr && particle->shape == RenderParticleShape::Sprite;
        if (sprite && !material->hasVolumetricFogVoxelizeSprite) {
            if (!material->volumetricFogVoxelizeSpriteFailureReported) {
                material->volumetricFogVoxelizeSpriteFailureReported = true;
                Log::Warning(LogRenderer,
                             "Render material {Index}:{Generation} has no {Input} volumetric fog "
                             "voxelization shaders (its usage does not list {Usage}); its sprites "
                             "are not added to the volumetric fog",
                             batch.material.slot.index, batch.material.slot.generation,
                             PlumeSpriteVertexInputName.name, PlumeSpriteVertexInputName.name);
            }

            continue;
        }

        // 그리는 instance 수와 draw 상수다. 상자는 묶음 인스턴스 × 격자 z, 입자의 상자는 물체
        // 하나 × 격자 z, sprite는 입자 × 물체 bounds 구가 덮는 slice 수다.
        uint64 instanceCount = static_cast<uint64>(batch.count) * slices;
        MeshDrawConstants draw{batch.offset, 0u, 0u, 0u};
        if (sprite) {
            const BoxSphereBounds<double>& bounds = scene.WorldBounds(particle->sceneRow);
            const uint32 spriteSlices =
                ComputeVolumetricFogSliceRange(
                    view.volumetricFog,
                    Dot(bounds.origin - view.view.cameraLocation, ViewForwardOf(view.view)),
                    bounds.sphereRadius)
                    .count;
            const bool identity = batch.offset == ParticleIdentityIndices;
            instanceCount = static_cast<uint64>(batch.count) * spriteSlices;
            draw = MeshDrawConstants{identity ? 0u : batch.offset, spriteSlices,
                                     identity ? MeshDrawFlagParticleIdentity : 0u,
                                     particle->recordElement};
        } else if (particle != nullptr) {
            instanceCount = batch.count > 0 ? slices : 0u;
            draw = MeshDrawConstants{gpuScene.GpuRowOf(particle->sceneRow), 0u,
                                     MeshDrawFlagObjectRow, 0u};
        }

        if (instanceCount == 0) {
            continue;
        }

        // 묶음이 덮어쓴 머티리얼 값이다(메시 pass와 같은 규칙 — 53.13절).
        const ParticleMaterialOverrides& particleOverrides =
            renderer_->Particles().MaterialOverrides();
        const ParticleMaterialSet* const particleSet =
            particle != nullptr && particle->materialSet != NoParticleMaterialSet
                ? &particleOverrides.Sets()[particle->materialSet]
                : nullptr;
        const Span<const RenderMaterialTextureOverride> textureOverrides =
            particleSet != nullptr ? particleOverrides.Textures(*particleSet)
                                   : Span<const RenderMaterialTextureOverride>();
        // 덮어쓴 텍스처가 준비될 때까지 그 묶음을 더하지 않는다(메시 pass와 같다 — 실패가 아니다).
        bool overridesReady = true;
        for (const RenderMaterialTextureOverride& entry : textureOverrides) {
            auto textureState = handles.State(RenderHandle{entry.texture.slot});
            overridesReady = overridesReady && textureState &&
                             textureState.Value() == RenderResourceState::Ready;
        }

        if (!overridesReady) {
            continue;
        }

        const MaterialPassShaders& shaders =
            sprite ? material->volumetricFogVoxelizeSprite : material->volumetricFogVoxelize;
        GraphicsPipelineRequest request;
        request.set = shaders.vertexSet;
        request.vertexEntry = shaders.vertexEntry;
        request.pixelSet = shaders.pixelSet;
        request.pixelEntry = shaders.pixelEntry;
        request.state.colorTargetCount = VolumetricFogVoxelTargetCount;
        graphics::ColorTargetBlend additive;
        additive.enable = true;
        additive.sourceColor = graphics::BlendFactor::One;
        additive.destinationColor = graphics::BlendFactor::One;
        additive.sourceAlpha = graphics::BlendFactor::One;
        additive.destinationAlpha = graphics::BlendFactor::One;
        for (uint32 target = 0; target < VolumetricFogVoxelTargetCount; ++target) {
            request.state.colorFormats[target] = VolumetricFogVoxelFormat;
            request.state.blend[target] = additive;
        }

        request.state.depthStencil.depthTest = false;
        request.state.depthStencil.depthWrite = false;
        request.state.raster.cullMode = graphics::CullMode::None;
        request.state.drawConstantBytes = sizeof(MeshDrawConstants);
        request.state.bindings = MeshPassBindingNames();
        auto pipeline = cache.FindOrCreate(request);
        auto drawMaterial = graph.Arena().TryNew<MaterialDraw>();
        auto textureBindings = graph.Arena().TryNewArray<MaterialTextureBinding>(
            MaterialTextureBindingCapacity(material->textures.Size()));
        auto pagedBindings = graph.Arena().TryNewArray<MaterialPagedTextureBinding>(
            MaterialPagedTextureBindingCapacity(material->textures.Size()));
        GraphPassAccesses accesses(graph);
        bool recorded = pipeline && drawMaterial && textureBindings && pagedBindings &&
                        instanceCount <= NumericLimits<uint32>::Max();
        GraphBuffer indexBuffer;
        if (recorded && sprite) {
            auto indices = ParticleIndexBuffer(device, handles, RenderParticleShape::Sprite);
            auto imported =
                indices ? ImportBufferOnce(graph, importedBuffers, indices.Value(), "MeshIndices")
                        : Result<GraphBuffer>::Failure(indices.Error());
            recorded = imported.IsOk();
            if (recorded) {
                indexBuffer = imported.Value();
                accesses.Buffer(indexBuffer, graphics::ResourceAccess::VertexOrIndex);
            }
        }

        uint32 textureCount = 0;
        for (usize index = 0; recorded && index < material->textures.Size(); ++index) {
            // 페이지로 나뉜 텍스처의 slot은 아래 AppendMaterialPagedTextureBindings가
            // 묶는다(48.10절 4).
            if (material->IsPagedTexture(index)) {
                continue;
            }

            RenderHandle textureHandle = material->textures[index];
            for (const RenderMaterialTextureOverride& entry : textureOverrides) {
                if (entry.parameter == material->textureParameters[index]) {
                    textureHandle = RenderHandle{entry.texture.slot};
                }
            }

            auto texture = ImportMaterialTexture(device, handles, graph, importedTextures,
                                                 *material, index, textureHandle);
            recorded = texture.IsOk();
            if (!recorded) {
                break;
            }

            accesses.Texture(texture.Value(), graphics::ResourceAccess::SrvGraphics);
            for (uint32 stage = 0; stage < MaterialStageCount; ++stage) {
                const uint32 bindSlot = shaders.textureSlots[index * MaterialStageCount + stage];
                if (bindSlot != NoMaterialBindingSlot) {
                    textureBindings.Value()[textureCount++] =
                        MaterialTextureBinding{MaterialStages[stage], bindSlot, texture.Value()};
                }
            }
        }

        // SVT는 프레임 0이다(48.10절 4).
        uint32 pagedTextureCount = 0;
        recorded =
            recorded && AppendMaterialPagedTextureBindings(
                            graph, accesses, graphics::ResourceAccess::SrvGraphics, *material,
                            shaders, 0, textureBindings.Value().Data(), textureCount,
                            pagedBindings.Value().Data(), pagedTextureCount, nullptr)
                            .IsOk();
        if (!recorded) {
            if (!material->recordFailureReported) {
                Log::Error(LogRenderer,
                           "Render material {Index}:{Generation} volumetric fog voxelization "
                           "could not be recorded{Link}; its volume is not added",
                           batch.material.slot.index, batch.material.slot.generation,
                           cache.LastLinkFailure());
                material->recordFailureReported = true;
            }

            continue;
        }

        if (!sceneParameters->systemTextures.perlinNoiseGradient.texture.IsNull()) {
            accesses
                .Texture(sceneParameters->systemTextures.perlinNoiseGradient.texture,
                         graphics::ResourceAccess::SrvGraphics)
                .Texture(sceneParameters->systemTextures.perlinNoise3D.texture,
                         graphics::ResourceAccess::SrvGraphics);
        }

        // VS·PS가 GPU Scene(인스턴스 데이터·번호 목록)을 읽는다 — 메시 pass처럼 장면 buffer를
        // 선언한다.
        const GraphBufferView sceneBuffers[] = {
            sceneParameters->sceneResources.instanceData.view,
            sceneParameters->sceneResources.instanceIndices.view,
            sceneParameters->sceneResources.instanceCustomData.view,
            sceneParameters->sceneResources.skinData.view,
            sceneParameters->sceneResources.morphDeltas.view,
            sceneParameters->sceneResources.clothVertices.view,
            sceneParameters->sceneResources.terrainData.view,
            sceneParameters->sceneResources.particleData.view};
        for (const GraphBufferView buffer : sceneBuffers) {
            if (!buffer.IsNull()) {
                accesses.BufferView(buffer, graphics::ResourceAccess::SrvGraphics);
            }
        }

        MaterialDraw& bound = *drawMaterial.Value();
        bound.slotMap = shaders.slotMap;
        bound.resourceMap = shaders.resourceMap.Get();
        bound.textureSamplerSlots = shaders.textureSamplerSlots.View();
        bound.constants = particleSet != nullptr
                              ? buffers.particleMaterialConstants[particle->materialSet]
                              : material->constants;
        for (uint32 stage = 0; stage < MaterialStageCount; ++stage) {
            bound.constantSlots[stage] = shaders.constantSlots[stage];
            bound.sharedWrapSlots[stage] = shaders.sharedWrapSlots[stage];
            bound.sharedClampSlots[stage] = shaders.sharedClampSlots[stage];
        }

        bound.textures = textureBindings.Value().Data();
        bound.textureCount = textureCount;
        bound.pagedTextures = pagedBindings.Value().Data();
        bound.pagedTextureCount = pagedTextureCount;
        const GraphTexture outputs[VolumetricFogVoxelTargetCount] = {scattering.Value(),
                                                                     emissive.Value()};
        for (const GraphTexture output : outputs) {
            GraphColorTarget color;
            color.texture = output;
            color.load = cleared ? GraphLoadAction::Load : GraphLoadAction::Clear;
            color.clear = VolumetricFogVoxelClear;
            accesses.ColorTarget(color);
        }

        cleared = true;
        VolumetricFogVoxelizeRecord record(bindings);
        record.pipeline = pipeline.Value();
        record.material = drawMaterial.Value();
        record.parameters = sceneParameters;
        record.draw = draw;
        record.viewport = graphics::Viewport{
            0.0f, 0.0f, static_cast<float>(atlas.extent.x), static_cast<float>(atlas.extent.y),
            0.0f, 1.0f};
        record.scissor = graphics::ScissorRect{0, 0, static_cast<uint32>(atlas.extent.x),
                                               static_cast<uint32>(atlas.extent.y)};
        record.instanceCount = static_cast<uint32>(instanceCount);
        record.indexBuffer = indexBuffer;
        record.section = sprite ? ParticleSection(*particle) : RenderMeshSection{};
        record.failures = failures.Value();
        if (auto added = graph.AddPass(VolumetricFogVoxelizePassName, GraphPassKind::Raster,
                                       GraphPassFlags::None, accesses,
                                       [record](GraphPassContext& pass) noexcept {
                                           ExecuteVolumetricFogVoxelize(pass, record);
                                       });
            !added) {
            return ResultType::Failure(added.Error());
        }
    }

    // 그린 묶음이 없으면(셰이더 없음·기록 실패) atlas를 쓰지 않는다.
    if (cleared) {
        targets.scattering = scattering.Value();
        targets.emissive = emissive.Value();
    }

    return ResultType::Success(targets);
}

} // namespace rocks::render
