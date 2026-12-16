#include <Renderer/RendererGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Graphics/Device.h>
#include <Platform/Atomics.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/FullscreenPass.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererLog.h>
#include <Renderer/VolumetricCloudGpu.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>

#include "RendererMaterialDraw.h"

// 볼륨 구름 추적 pass다(Docs/Design/Renderer 44.5b절 VC2 — UE VolumetricCloudRendering.cpp
// RenderVolumetricCloudsInternal의 PS 경로). 구름 머티리얼의 추적 PS를 view의 1/2 해상도 텍스처
// 둘((휘도, 투과율)·(앞 깊이, 추적 깊이))에 그린다. 1/2 깊이·합성은 VolumetricCloudGpu다.
namespace rocks::render {

namespace {

TraceScopeName VolumetricCloudTracePassName("Renderer.VolumetricCloudTrace");
// 추적 출력 수다.
constexpr uint32 VolumetricCloudTraceTargetCount = 2;

struct VolumetricCloudTraceRecord {
    explicit VolumetricCloudTraceRecord(const SharedConstantBindings& source) noexcept
        : bindings(source) {
    }

    graphics::PipelineHandle pipeline;
    const MaterialDraw* material = nullptr;
    SharedConstantBindings bindings;
    const MeshPassParameters* parameters = nullptr;
    MeshDrawConstants draw{};
    graphics::Viewport viewport;
    graphics::ScissorRect scissor;
    uint32* failures = nullptr;
};

void ExecuteVolumetricCloudTrace(GraphPassContext& pass,
                                 const VolumetricCloudTraceRecord& record) noexcept {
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
        // 틀린 값을 조용히 쓰지 않는다(그래프마다 Error 한 번 — 추적 텍스처는 지운 "구름 없음"
        // 값이다).
        if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
            Log::Error(LogRenderer,
                       "Renderer volumetric cloud tracing could not bind its {What}; the cloud "
                       "is not drawn this frame",
                       failed);
        }

        return;
    }

    DrawFullscreenTriangle(commands);
}

} // namespace

const char* RendererGpu::PrepareVolumetricCloudPass(const RenderMaterial& material,
                                                    uint32 textureCount,
                                                    MaterialGpu& entry) noexcept {
    if (!VolumetricCloudTracePassNeeded(material.traits)) {
        return nullptr;
    }

    auto vertex = shaders_->FindEntry(FullscreenTriangleVertexType.hash, shader::NoVertexInputType);
    if (!vertex) {
        return "the engine shader set has no FullscreenTriangleVertex";
    }

    auto pixel = project_->FindMaterialEntry(material.bundleId, VolumetricCloudTracePixelType.hash,
                                             shader::NoVertexInputType);
    if (!pixel) {
        return "the volumetric cloud tracing shader is missing from the project shader set";
    }

    if (!OpenMaterialPass(*shaders_, vertex.Value(), *project_, pixel.Value(), textureCount,
                          entry.volumetricCloud)) {
        return "volumetric cloud tracing binding maps could not be built";
    }

    entry.hasVolumetricCloud = true;
    return nullptr;
}

Result<VolumetricCloudTraceTargets> RendererGpu::AddVolumetricCloudTracePass(
    graphics::Device& device, const RenderHandleTable& handles, RenderGraph& graph,
    PipelineCache& cache, Array<ImportedTexture>& importedTextures,
    const MeshPassParameters& sceneParameters, const SharedConstantBindings& bindings,
    RenderMaterialId cloudMaterial, const VolumetricCloudTraceInputs& inputs) noexcept {
    using ResultType = Result<VolumetricCloudTraceTargets>;
    VolumetricCloudTraceTargets targets;
    MaterialGpu* material = PrepareMaterial(device, cloudMaterial);
    if (material == nullptr || !material->hasVolumetricCloud) {
        // 준비 실패는 PrepareMaterial이 revision마다 알린다. PS가 없으면 여기서 한 번 알린다.
        if (material != nullptr && !material->volumetricCloudFailureReported) {
            material->volumetricCloudFailureReported = true;
            Log::Warning(LogRenderer,
                         "Render material {Index}:{Generation} has no volumetric cloud tracing "
                         "shader (not a Volume material); the volumetric cloud is not drawn",
                         cloudMaterial.slot.index, cloudMaterial.slot.generation);
        }

        return ResultType::Success(targets);
    }

    const MaterialPassShaders& shaders = material->volumetricCloud;
    GraphicsPipelineRequest request;
    request.set = shaders.vertexSet;
    request.vertexEntry = shaders.vertexEntry;
    request.pixelSet = shaders.pixelSet;
    request.pixelEntry = shaders.pixelEntry;
    request.state.colorTargetCount = VolumetricCloudTraceTargetCount;
    request.state.colorFormats[0] = VolumetricCloudColorFormat;
    request.state.colorFormats[1] = VolumetricCloudDepthFormat;
    request.state.depthStencil.depthTest = false;
    request.state.depthStencil.depthWrite = false;
    request.state.raster.cullMode = graphics::CullMode::None;
    request.state.drawConstantBytes = sizeof(MeshDrawConstants);
    request.state.bindings = MeshPassBindingNames();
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
        auto texture =
            ImportTextureOnce(device, handles, graph, importedTextures, material->textures[index]);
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

    if (!recorded) {
        if (!material->recordFailureReported) {
            Log::Error(LogRenderer,
                       "Render material {Index}:{Generation} volumetric cloud tracing could not "
                       "be recorded{Link}; the volumetric cloud is not drawn",
                       cloudMaterial.slot.index, cloudMaterial.slot.generation,
                       cache.LastLinkFailure());
            material->recordFailureReported = true;
        }

        return ResultType::Success(targets);
    }

    // 장면 파라미터를 복사해 1/2 깊이·먼 하늘빛 LUT·sky SH를 바꾼다.
    *parameters = sceneParameters;
    parameters->sceneDepth.texture = inputs.halfDepth;
    parameters->skyDistantLightLut.texture = inputs.distantSkyLightLut;
    parameters->forwardLight.skyIrradiance.texture = inputs.skyIrradiance;
    // 파란 잡음(44.5c절 VC3 — 주 view jitter)은 이 pass만 묶는다.
    parameters->systemTextures.blueNoise.texture = inputs.blueNoise;
    accesses.Texture(inputs.halfDepth, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.distantSkyLightLut, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.skyIrradiance, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.blueNoise, graphics::ResourceAccess::SrvGraphics);
    if (!sceneParameters.systemTextures.perlinNoiseGradient.texture.IsNull()) {
        accesses
            .Texture(sceneParameters.systemTextures.perlinNoiseGradient.texture,
                     graphics::ResourceAccess::SrvGraphics)
            .Texture(sceneParameters.systemTextures.perlinNoise3D.texture,
                     graphics::ResourceAccess::SrvGraphics);
    }

    // 머티리얼 공급이 GPU Scene 읽기를 include한다 — 메시 pass처럼 장면 buffer를 선언한다.
    const GraphBufferView sceneBuffers[] = {sceneParameters.sceneResources.instanceData.view,
                                            sceneParameters.sceneResources.instanceIndices.view,
                                            sceneParameters.sceneResources.skinData.view,
                                            sceneParameters.sceneResources.morphDeltas.view};
    for (const GraphBufferView buffer : sceneBuffers) {
        if (!buffer.IsNull()) {
            accesses.BufferView(buffer, graphics::ResourceAccess::SrvGraphics);
        }
    }

    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(inputs.traceSize.x);
    desc.height = static_cast<uint32>(inputs.traceSize.y);
    desc.format = VolumetricCloudColorFormat;
    desc.usage = graphics::TextureUsage::RenderTarget;
    auto color = graph.CreateTexture(desc, "VolumetricCloudColor");
    desc.format = VolumetricCloudDepthFormat;
    auto depth = graph.CreateTexture(desc, "VolumetricCloudDepth");
    if (!color || !depth) {
        return ResultType::Failure(!color ? color.Error() : depth.Error());
    }

    // 두 대상을 "구름 없음"((0, 0, 0, 1)·(65504, 65504))으로 지운다 — 묶기가 실패해 그리지 않으면
    // 합성이 장면을 그대로 둔다(44.5b절 개정 421).
    const float noDepthKm = static_cast<float>(VolumetricCloudNoDepthKm);
    const GraphTexture outputs[VolumetricCloudTraceTargetCount] = {color.Value(), depth.Value()};
    const graphics::ClearColor clears[VolumetricCloudTraceTargetCount] = {
        graphics::ClearColor{0.0f, 0.0f, 0.0f, 1.0f},
        graphics::ClearColor{noDepthKm, noDepthKm, 0.0f, 0.0f}};
    for (uint32 index = 0; index < VolumetricCloudTraceTargetCount; ++index) {
        GraphColorTarget target;
        target.texture = outputs[index];
        target.load = GraphLoadAction::Clear;
        target.clear = clears[index];
        accesses.ColorTarget(target);
    }

    MaterialDraw& bound = *drawMaterial.Value();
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
    VolumetricCloudTraceRecord record(bindings);
    record.pipeline = pipeline.Value();
    record.material = drawMaterial.Value();
    record.parameters = parameters;
    record.viewport = graphics::Viewport{
        0.0f, 0.0f, static_cast<float>(inputs.traceSize.x), static_cast<float>(inputs.traceSize.y),
        0.0f, 1.0f};
    record.scissor = graphics::ScissorRect{0, 0, static_cast<uint32>(inputs.traceSize.x),
                                           static_cast<uint32>(inputs.traceSize.y)};
    record.failures = failures.Value();
    if (auto added = graph.AddPass(VolumetricCloudTracePassName, GraphPassKind::Raster,
                                   GraphPassFlags::None, accesses,
                                   [record](GraphPassContext& pass) noexcept {
                                       ExecuteVolumetricCloudTrace(pass, record);
                                   });
        !added) {
        return ResultType::Failure(added.Error());
    }

    targets.color = color.Value();
    targets.depth = depth.Value();
    return ResultType::Success(targets);
}

RendererGpu::VolumetricCloudHistoryHandles
RendererGpu::LatestVolumetricCloudHistory(RenderSceneId scene, ViewId view) const noexcept {
    VolumetricCloudHistoryHandles out;
    if (const SceneBuffers* buffers = FindScene(scene)) {
        for (const VolumetricCloudHistoryEntry& entry : buffers->latestVolumetricCloud) {
            if (entry.view == view) {
                out.color = entry.color;
                out.depth = entry.depth;
                out.size = entry.size;
                out.frameId = entry.frameId;
                break;
            }
        }
    }

    return out;
}

} // namespace rocks::render
