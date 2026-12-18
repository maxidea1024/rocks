#include <Renderer/RendererGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Graphics/Device.h>
#include <Platform/Atomics.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/FullscreenPass.h>
#include <RenderBase/PipelineStatePresets.h>
#include <RenderBase/ShaderParameters.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/HeterogeneousVolume.h>
#include <Renderer/InstanceCullingGpu.h>
#include <Renderer/RenderView.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>

#include "RendererMaterialDraw.h"

// 이종 볼륨 pass다(Docs/Design/Renderer 47.5b절 HV2 — UE HeterogeneousVolumesLiveShadingPipeline.cpp
// RenderWithTransmittanceVolumePipeline, HeterogeneousVolumes.cpp Composite). view 크기 휘도 타깃을
// (0, 0, 0, 1)로 지우고 가까운 볼륨부터 머티리얼 단일 산란 CS를 하나씩 돌린 뒤(앞 볼륨의 투과율이 뒤
// 볼륨의 시작 투과율이다) 합성 PS가 장면 색에 섞는다.
namespace rocks::render {

namespace {

TraceScopeName HeterogeneousVolumeClearPassName("Renderer.HeterogeneousVolumeClear");
TraceScopeName HeterogeneousVolumePassName("Renderer.HeterogeneousVolume");
TraceScopeName HeterogeneousVolumeComposePassName("Renderer.HeterogeneousVolumeCompose");

// 휘도 타깃 형식이다(UE PF_FloatRGBA — rgb 휘도 × 노출 전 배율, a 회색 투과율).
constexpr graphics::PixelFormat HeterogeneousVolumeRadianceFormat =
    graphics::PixelFormat::RGBA16Float;

// 단일 산란 CS의 파이프라인 이름 표다: 메시 pass 이름에서 skin slot을 광원 번호 목록으로 바꾸고(CS는
// 정점 입력이 없어 skin을 읽지 않는다 — 구름 추적 CS와 같은 방식) 쓰기 slot 0이 휘도 타깃이다.
graphics::PipelineBindingNames HeterogeneousVolumeBindingNames() noexcept {
    graphics::PipelineBindingNames names = MeshPassBindingNames();
    names.bufferViews[SkinDataSlot] = HeterogeneousVolumeLightsName;
    names.writableTextures[0] = HeterogeneousVolumeRadianceOutputName;
    return names;
}

// 합성 섞기다(UE RWColor.rgb = Radiance + Color × T, RWColor.a = Color.a × T — One·SrcAlpha,
// 알파 Zero·SrcAlpha).
constexpr graphics::ColorTargetBlend HeterogeneousVolumeComposeBlend() noexcept {
    graphics::ColorTargetBlend blend;
    blend.enable = true;
    blend.sourceColor = graphics::BlendFactor::One;
    blend.destinationColor = graphics::BlendFactor::SourceAlpha;
    blend.sourceAlpha = graphics::BlendFactor::Zero;
    blend.destinationAlpha = graphics::BlendFactor::SourceAlpha;
    return blend;
}

// 볼륨 하나의 dispatch다(그래프 arena).
struct HeterogeneousVolumeRecord {
    explicit HeterogeneousVolumeRecord(const SharedConstantBindings& source) noexcept
        : bindings(source) {
    }

    graphics::PipelineHandle pipeline;
    const MaterialDraw* material = nullptr;
    const ShaderBindingMap* constantMap = nullptr;
    SharedConstantBindings bindings;
    const MeshPassParameters* parameters = nullptr;
    HeterogeneousVolumeConstants constants{};
    GraphTextureView output;
    uint32 groupsX = 0;
    uint32 groupsY = 0;
    uint32* failures = nullptr;
};

void ExecuteHeterogeneousVolume(GraphPassContext& pass,
                                const HeterogeneousVolumeRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    commands.SetPipeline(record.pipeline);
    const MaterialDraw& material = *record.material;
    const MeshDrawConstants draw{};
    const Span<const uint8> bytes(reinterpret_cast<const uint8*>(&record.constants),
                                  sizeof(record.constants));
    // 실패한 첫 묶기를 남긴다(원인을 모르면 고칠 수 없다).
    const char* failed = nullptr;
    if (!record.bindings.Apply(commands, material.slotMap)) {
        failed = "shared constants";
    } else if (!pass.SetParameters(*material.resourceMap, record.parameters)) {
        failed = "scene resources";
    } else if (!BindMaterial(pass, material)) {
        failed = "material constants or textures";
    } else if (!commands.SetDrawConstants(graphics::DrawConstantBytes(draw))) {
        failed = "draw constants";
    } else {
        for (const ShaderConstantPlacement& placement : record.constantMap->Placements()) {
            if (!commands.SetConstantData(ShaderStageOfBit(placement.stage), placement.slot,
                                          bytes)) {
                failed = "volume constants";
                break;
            }
        }
    }

    if (failed != nullptr) {
        // 틀린 값을 조용히 쓰지 않는다(그래프마다 Error 한 번 — 타깃은 지운 "볼륨 없음" 값이다).
        if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
            Log::Error(LogRenderer,
                       "Renderer heterogeneous volume could not bind its {What}; the volume is "
                       "not drawn this frame",
                       failed);
        }

        return;
    }

    commands.SetWritableTexture(0, pass.View(record.output));
    commands.Dispatch(record.groupsX, record.groupsY);
}

// 합성 pass 기록이다.
struct HeterogeneousVolumeComposeRecord {
    explicit HeterogeneousVolumeComposeRecord(const SharedConstantBindings& source) noexcept
        : bindings(source) {
    }

    SharedConstantBindings bindings;
    SharedConstantSlotMap slotMap;
    const ShaderResourceMap* resourceMap = nullptr;
    const HeterogeneousVolumeComposeParameters* parameters = nullptr;
    graphics::Viewport viewport;
    graphics::ScissorRect scissor;
    graphics::PipelineHandle pipeline;
    uint32* failures = nullptr;
};

void ExecuteHeterogeneousVolumeCompose(GraphPassContext& pass,
                                       const HeterogeneousVolumeComposeRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    commands.SetPipeline(record.pipeline);
    commands.SetViewport(record.viewport);
    commands.SetScissor(record.scissor);
    const char* failed = nullptr;
    if (!record.bindings.Apply(commands, record.slotMap)) {
        failed = "shared constants";
    } else if (!pass.SetParameters(*record.resourceMap, record.parameters)) {
        failed = "resources";
    }

    if (failed != nullptr) {
        if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
            Log::Error(LogRenderer,
                       "Renderer heterogeneous volume compose could not bind its {What}; the "
                       "volumes are not composed this frame",
                       failed);
        }

        return;
    }

    DrawFullscreenTriangle(commands);
}

// 형식이 storage 읽기·쓰기(UE typed UAV load)를 모두 갖는가다.
bool HeterogeneousVolumeStorageReadWrite(graphics::Device& device) noexcept {
    return graphics::HasPixelFormatCaps(
        device.GetPixelFormatCaps(HeterogeneousVolumeRadianceFormat),
        graphics::PixelFormatCaps::StorageRead | graphics::PixelFormatCaps::StorageWrite);
}

// 묶음 수다(올림).
uint32 HeterogeneousVolumeGroups(int32 size) noexcept {
    return (static_cast<uint32>(size) + HeterogeneousVolumeGroupSize - 1) /
           HeterogeneousVolumeGroupSize;
}

// 볼륨 하나의 pass 상수다(47.5b절 — translated world 행렬·상위 위치, local bounds, 해상도, step).
HeterogeneousVolumeConstants MakeHeterogeneousVolumeConstants(
    const HeterogeneousVolumeViewItem& item, const HeterogeneousVolumeSettings& settings,
    const RenderView& view) noexcept {
    HeterogeneousVolumeConstants constants{};
    const RenderHeterogeneousVolumeDesc& desc = item.desc;
    // A × B는 A를 먼저 적용한다(instance → local → world → translated world).
    const Mat4d instanceToWorld = desc.instanceToLocal * desc.localToWorld;
    const Mat4d toTranslated = instanceToWorld * Mat4d::Translation(-view.cameraLocation);
    constants.hvLocalToTranslated = ToShaderMatrix(toTranslated);
    // 역행렬이 없으면(크기 0 축) 호출자가 그 볼륨을 건너뛴다.
    auto inverse = toTranslated.TryInverse();
    constants.hvTranslatedToLocal =
        ToShaderMatrix(inverse ? inverse.Value() : Mat4d::Identity());
    const Vec3d origin = instanceToWorld.GetTranslation();
    shader::ShaderFloat3 high;
    shader::ShaderFloat3 low;
    SplitDoubleFloat(origin, high, low);
    Mat4d relative = instanceToWorld;
    relative.m[12] = origin.x - static_cast<double>(high.x);
    relative.m[13] = origin.y - static_cast<double>(high.y);
    relative.m[14] = origin.z - static_cast<double>(high.z);
    constants.hvLocalToRelative = ToShaderMatrix(relative);
    constants.hvPositionHigh = {high.x, high.y, high.z, 0.0f};
    constants.hvBoundsOrigin = {desc.localBoundsOrigin.x, desc.localBoundsOrigin.y,
                                desc.localBoundsOrigin.z, settings.maxTraceDistance};
    const int32 maxSteps = settings.maxStepCount > 0 ? settings.maxStepCount : 1;
    constants.hvBoundsExtent = {desc.localBoundsExtent.x, desc.localBoundsExtent.y,
                                desc.localBoundsExtent.z, static_cast<float>(maxSteps)};
    constants.hvResolution = {static_cast<float>(desc.voxelResolution.x),
                              static_cast<float>(desc.voxelResolution.y),
                              static_cast<float>(desc.voxelResolution.z), 0.0f};
    constants.hvSteps = {settings.stepSize, desc.stepFactor, settings.shadowStepSize,
                         desc.shadowStepFactor};
    constants.hvLights = {item.lightOffset, item.lightCount, 0u, 0u};
    return constants;
}

} // namespace

const char* RendererGpu::PrepareHeterogeneousVolumePass(const RenderMaterial& material,
                                                        uint32 textureCount,
                                                        MaterialGpu& entry) noexcept {
    if (!HeterogeneousVolumePassNeeded(material.traits)) {
        return nullptr;
    }

    // CS는 형식이 compute·typed UAV load를 컴파일했을 때만 있다(GLES는 없다 — 그리려는 view가
    // 볼륨마다 알린다).
    auto compute = project_->FindMaterialEntry(
        material.bundleId, HeterogeneousVolumeSingleScatteringComputeType.hash,
        shader::NoVertexInputType);
    if (!compute) {
        return nullptr;
    }

    if (!OpenMaterialComputePass(*project_, compute.Value(), HeterogeneousVolumeBindingNames(),
                                 textureCount, entry.heterogeneousVolume)) {
        return "heterogeneous volume binding maps could not be built";
    }

    const shader::ShaderBindingLayout* stages[] = {project_->BindingLayout(compute.Value())};
    const char* reason = nullptr;
    auto map = ShaderBindingMap::Build(
        shader::ShaderParameterLayoutOf<HeterogeneousVolumeConstants>(), stages, &reason);
    if (!map) {
        Log::Error(LogRenderer, "Renderer heterogeneous volume constant map failed: {Reason}",
                   reason != nullptr ? reason : "no reason");
        return "the heterogeneous volume constant map could not be built";
    }

    entry.heterogeneousVolumeConstants = map.Value();
    entry.hasHeterogeneousVolume = true;
    return nullptr;
}

Result<GraphTexture> RendererGpu::AddHeterogeneousVolumePasses(
    graphics::Device& device, const RenderHandleTable& handles, RenderGraph& graph,
    PipelineCache& cache, Array<ImportedTexture>& importedTextures, const RenderViewResult& view,
    const MeshPassParameters& sceneParameters, const SharedConstantBindings& bindings,
    const HeterogeneousVolumeInputs& inputs) noexcept {
    using ResultType = Result<GraphTexture>;
    const HeterogeneousVolumeView& volumes = view.heterogeneousVolumes;
    if (volumes.volumes.IsEmpty()) {
        return ResultType::Success(GraphTexture{});
    }

    if (inputs.sceneDepth.IsNull() || inputs.lightData.IsNull() || inputs.shadowAtlas.IsNull()) {
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    // 장치가 휘도 타깃을 읽고 쓰지 못하면(UE DoesPlatformSupportHeterogeneousVolumes) 그리지 않는다.
    if (!HeterogeneousVolumeStorageReadWrite(device)) {
        if (!heterogeneousVolumeUnsupportedReported_) {
            heterogeneousVolumeUnsupportedReported_ = true;
            Log::Warning(LogRenderer,
                         "Renderer heterogeneous volumes need RGBA16Float storage read and write; "
                         "the volumes are not drawn (reported once)");
        }

        return ResultType::Success(GraphTexture{});
    }

    // 광원 번호 목록(볼륨마다 (시작, 수) — 비면 0 하나)이다.
    const uint32 noLights[] = {0u};
    const Span<const uint32> lightIndices =
        volumes.lightIndices.IsEmpty()
            ? Span<const uint32>(noLights, 1)
            : Span<const uint32>(volumes.lightIndices.Data(), volumes.lightIndices.Size());
    auto lights = UploadUintBuffer(graph, lightIndices, "HeterogeneousVolumeLights");
    if (!lights) {
        return ResultType::Failure(lights.Error());
    }

    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(view.view.renderSize.x + view.view.viewRectMin.x);
    desc.height = static_cast<uint32>(view.view.renderSize.y + view.view.viewRectMin.y);
    desc.format = HeterogeneousVolumeRadianceFormat;
    desc.usage = graphics::TextureUsage::RenderTarget | graphics::TextureUsage::Storage;
    auto radiance = graph.CreateTexture(desc, "HeterogeneousVolumeRadiance");
    if (!radiance) {
        return ResultType::Failure(radiance.Error());
    }

    // (0, 0, 0, 1)로 지운다(UE FLinearColor::Black — 볼륨 없음 = 장면 그대로). 묶기가 실패해
    // dispatch하지 않아도 합성이 장면을 그대로 둔다.
    {
        GraphPassAccesses clearAccesses(graph);
        GraphColorTarget target;
        target.texture = radiance.Value();
        target.load = GraphLoadAction::Clear;
        target.clear = graphics::ClearColor{0.0f, 0.0f, 0.0f, 1.0f};
        clearAccesses.ColorTarget(target);
        if (auto added = graph.AddPass(HeterogeneousVolumeClearPassName, GraphPassKind::Raster,
                                       GraphPassFlags::None, clearAccesses,
                                       [](GraphPassContext&) noexcept {});
            !added) {
            return ResultType::Failure(added.Error());
        }
    }

    graphics::TextureViewDesc writeDesc;
    writeDesc.access = graphics::ViewAccess::ReadWrite;
    auto output = graph.CreateTextureView(radiance.Value(), writeDesc);
    if (!output) {
        return ResultType::Failure(output.Error());
    }

    const HeterogeneousVolumeSettings& settings = renderer_->GetHeterogeneousVolumeSettings();
    const graphics::ResourceAccess srv = graphics::ResourceAccess::SrvCompute;
    for (const HeterogeneousVolumeViewItem& item : volumes.volumes) {
        MaterialGpu* material = PrepareMaterial(device, item.material);
        if (material == nullptr || !material->hasHeterogeneousVolume) {
            // 준비 실패는 PrepareMaterial이 revision마다 알린다. CS가 없으면 여기서 한 번 알린다
            // (Volume 영역이 아니거나 형식이 CS를 쿠킹하지 않음 — UE는 기본 머티리얼로 바꾸지만
            // 조용히 대체하지 않는다, 47.2절).
            if (material != nullptr && !material->heterogeneousVolumeFailureReported) {
                material->heterogeneousVolumeFailureReported = true;
                Log::Warning(LogRenderer,
                             "Render material {Index}:{Generation} has no heterogeneous volume "
                             "shader (not a Volume material or the format has no compute "
                             "path); the heterogeneous volume is not drawn",
                             item.material.slot.index, item.material.slot.generation);
            }

            continue;
        }

        // 크기 0 축이라 역행렬이 없으면 그리지 않는다(빈 볼륨).
        const Mat4d toTranslated = item.desc.instanceToLocal * item.desc.localToWorld *
                                   Mat4d::Translation(-view.view.cameraLocation);
        if (!toTranslated.TryInverse()) {
            continue;
        }

        const MaterialPassShaders& shaders = material->heterogeneousVolume;
        ComputePipelineRequest request;
        request.set = shaders.computeSet;
        request.computeEntry = shaders.computeEntry;
        request.state.drawConstantBytes = sizeof(MeshDrawConstants);
        request.state.bindings = HeterogeneousVolumeBindingNames();
        auto pipeline = cache.FindOrCreate(request);
        auto drawMaterial = graph.Arena().TryNew<MaterialDraw>();
        auto textureBindings = graph.Arena().TryNewArray<MaterialTextureBinding>(
            material->textures.Size() * MaterialStageCount + 1);
        auto* parameters = graph.AllocateParameters<MeshPassParameters>();
        auto failures = graph.Arena().TryNew<uint32>(0u);
        if (!drawMaterial || !textureBindings || parameters == nullptr || !failures) {
            return ResultType::Failure(ErrorCode::OutOfMemory);
        }

        GraphPassAccesses accesses(graph);
        bool recorded = pipeline.IsOk();
        uint32 textureCount = 0;
        for (usize index = 0; recorded && index < material->textures.Size(); ++index) {
            auto texture = ImportTextureOnce(device, handles, graph, importedTextures,
                                             material->textures[index]);
            recorded = texture.IsOk();
            if (!recorded) {
                break;
            }

            accesses.Texture(texture.Value(), srv);
            for (uint32 stage = 0; stage < MaterialStageCount; ++stage) {
                const uint32 bindSlot = shaders.textureSlots[index * MaterialStageCount + stage];
                if (bindSlot != NoMaterialBindingSlot) {
                    textureBindings.Value()[textureCount++] = MaterialTextureBinding{
                        MaterialBindStage(shaders.compute, stage), bindSlot, texture.Value()};
                }
            }
        }

        if (!recorded) {
            if (!material->recordFailureReported) {
                Log::Error(LogRenderer,
                           "Render material {Index}:{Generation} heterogeneous volume could not "
                           "be recorded{Link}; the heterogeneous volume is not drawn",
                           item.material.slot.index, item.material.slot.generation,
                           cache.LastLinkFailure());
                material->recordFailureReported = true;
            }

            continue;
        }

        // 장면 파라미터를 복사해 장면 깊이·광원 데이터·그림자 atlas·광원 번호 목록을 바꾼다.
        *parameters = sceneParameters;
        parameters->sceneDepth.texture = inputs.sceneDepth;
        parameters->forwardLight.lightData.view = inputs.lightData;
        parameters->forwardLight.shadowAtlas.texture = inputs.shadowAtlas;
        parameters->heterogeneousVolumeLights.view = lights.Value();
        accesses.Texture(inputs.sceneDepth, srv)
            .BufferView(inputs.lightData, srv)
            .Texture(inputs.shadowAtlas, srv)
            .BufferView(lights.Value(), srv);
        if (!sceneParameters.systemTextures.perlinNoiseGradient.texture.IsNull()) {
            accesses.Texture(sceneParameters.systemTextures.perlinNoiseGradient.texture, srv)
                .Texture(sceneParameters.systemTextures.perlinNoise3D.texture, srv);
        }

        // 머티리얼 공급이 GPU Scene 읽기를 include한다 — 메시 pass처럼 장면 buffer를 선언한다.
        const GraphBufferView sceneBuffers[] = {
            sceneParameters.sceneResources.instanceData.view,
            sceneParameters.sceneResources.instanceIndices.view,
            sceneParameters.sceneResources.skinData.view,
            sceneParameters.sceneResources.morphDeltas.view,
            sceneParameters.sceneResources.clothVertices.view};
        for (const GraphBufferView buffer : sceneBuffers) {
            if (!buffer.IsNull()) {
                accesses.BufferView(buffer, srv);
            }
        }

        accesses.TextureView(output.Value(), graphics::ResourceAccess::UavCompute);
        MaterialDraw& bound = *drawMaterial.Value();
        bound.compute = shaders.compute;
        bound.slotMap = shaders.slotMap;
        bound.resourceMap = shaders.resourceMap.Get();
        bound.constants = material->constants;
        for (uint32 stage = 0; stage < MaterialStageCount; ++stage) {
            bound.constantSlots[stage] = shaders.constantSlots[stage];
            bound.sharedWrapSlots[stage] = shaders.sharedWrapSlots[stage];
            bound.sharedClampSlots[stage] = shaders.sharedClampSlots[stage];
        }

        bound.textures = textureBindings.Value().Data();
        bound.textureCount = textureCount;
        HeterogeneousVolumeRecord record(bindings);
        record.pipeline = pipeline.Value();
        record.material = drawMaterial.Value();
        record.constantMap = &material->heterogeneousVolumeConstants;
        record.parameters = parameters;
        record.constants = MakeHeterogeneousVolumeConstants(item, settings, view.view);
        record.output = output.Value();
        record.groupsX = HeterogeneousVolumeGroups(view.view.renderSize.x);
        record.groupsY = HeterogeneousVolumeGroups(view.view.renderSize.y);
        record.failures = failures.Value();
        if (auto added = graph.AddPass(HeterogeneousVolumePassName, GraphPassKind::Compute,
                                       GraphPassFlags::None, accesses,
                                       [record](GraphPassContext& pass) noexcept {
                                           ExecuteHeterogeneousVolume(pass, record);
                                       });
            !added) {
            return ResultType::Failure(added.Error());
        }
    }

    return ResultType::Success(radiance.Value());
}

Result<void> RendererGpu::AddHeterogeneousVolumeComposePass(
    RenderGraph& graph, PipelineCache& cache, GraphTexture sceneColor, GraphTexture radiance,
    const RenderView& view, const SharedConstantBindings& bindings) noexcept {
    if (sceneColor.IsNull() || radiance.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 엔진 집합이 옛 쿠킹이면 열리지 않았다 — 한 번 알리고 그리지 않는다.
    if (!heterogeneousVolumeCompose_.IsOpen()) {
        if (!heterogeneousVolumeComposeMissingReported_) {
            heterogeneousVolumeComposeMissingReported_ = true;
            Log::Error(LogRenderer,
                       "Renderer heterogeneous volume compose shader is missing from the engine "
                       "shader set (stale cook); the volumes are not composed");
        }

        return Result<void>::Success();
    }

    auto request = FullscreenPipelineRequest(*shaders_, heterogeneousVolumeCompose_.entry,
                                             RendererSceneColorFormat);
    if (!request) {
        return Result<void>::Failure(request.Error());
    }

    GraphicsPipelineRequest pipeline = request.Value();
    pipeline.vertexEntry = heterogeneousVolumeVertexEntry_;
    SetBlend(pipeline.state, HeterogeneousVolumeComposeBlend());
    auto handle = cache.FindOrCreate(pipeline);
    if (!handle) {
        Log::Error(LogRenderer,
                   "Renderer heterogeneous volume compose pipeline could not be created: {Error}",
                   ErrorCodeName(handle.Error()));
        return Result<void>::Failure(handle.Error());
    }

    auto* parameters = graph.AllocateParameters<HeterogeneousVolumeComposeParameters>();
    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (parameters == nullptr || !failures) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    parameters->heterogeneousVolumeRadiance.texture = radiance;
    GraphColorTarget color;
    color.texture = sceneColor;
    color.load = GraphLoadAction::Load;
    GraphPassAccesses accesses(graph);
    accesses.ColorTarget(color).Texture(radiance, graphics::ResourceAccess::SrvGraphics);
    HeterogeneousVolumeComposeRecord record(bindings);
    record.slotMap = heterogeneousVolumeCompose_.slotMap;
    record.resourceMap = heterogeneousVolumeCompose_.resourceMap.Get();
    record.parameters = parameters;
    record.viewport = graphics::Viewport{static_cast<float>(view.viewRectMin.x),
                                         static_cast<float>(view.viewRectMin.y),
                                         static_cast<float>(view.renderSize.x),
                                         static_cast<float>(view.renderSize.y),
                                         0.0f,
                                         1.0f};
    record.scissor = graphics::ScissorRect{
        static_cast<uint32>(view.viewRectMin.x), static_cast<uint32>(view.viewRectMin.y),
        static_cast<uint32>(view.renderSize.x), static_cast<uint32>(view.renderSize.y)};
    record.pipeline = handle.Value();
    record.failures = failures.Value();
    auto added = graph.AddPass(HeterogeneousVolumeComposePassName, GraphPassKind::Raster,
                               GraphPassFlags::None, accesses,
                               [record](GraphPassContext& pass) noexcept {
                                   ExecuteHeterogeneousVolumeCompose(pass, record);
                               });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

} // namespace rocks::render
