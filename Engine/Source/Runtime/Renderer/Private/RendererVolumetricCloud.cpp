#include <Renderer/RendererGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Graphics/Device.h>
#include <Platform/Atomics.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/FullscreenPass.h>
#include <RenderBase/ShaderSet.h>
#include <RenderBase/SharedConstantBindings.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererLog.h>
#include <Renderer/VolumetricCloud.h>
#include <Renderer/VolumetricCloudGpu.h>
#include <Renderer/VolumetricCloudShadow.h>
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
TraceScopeName VolumetricCloudTraceClearPassName("Renderer.VolumetricCloudTraceClear");
TraceScopeName
    VolumetricCloudEmptySpaceSkippingPassName("Renderer.VolumetricCloudEmptySpaceSkipping");
TraceScopeName VolumetricCloudShadowTracePassName("Renderer.VolumetricCloudShadowTrace");
// 추적 출력 수다. min/max 갈래(44.5g절 VC8c)는 closest 색을 하나 더 쓴다.
constexpr uint32 VolumetricCloudTraceTargetCount = 2;
constexpr uint32 VolumetricCloudTraceMinMaxTargetCount = 3;

// 직접 배치(44.5f절 VC6c2)의 장면 색 섞기다(UE TStaticBlendState<CW_RGBA, BO_Add, BF_One,
// BF_SourceAlpha, BO_Add, BF_Zero, BF_SourceAlpha>).
constexpr graphics::ColorTargetBlend VolumetricCloudDirectBlend() noexcept {
    graphics::ColorTargetBlend blend;
    blend.enable = true;
    blend.sourceColor = graphics::BlendFactor::One;
    blend.destinationColor = graphics::BlendFactor::SourceAlpha;
    blend.sourceAlpha = graphics::BlendFactor::Zero;
    blend.destinationAlpha = graphics::BlendFactor::SourceAlpha;
    return blend;
}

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
    // CS 갈래(44.5g절 VC8a)면 참이고 쓰기 view 셋(slot 0·1·2)과 묶음 수를 쓴다. slot 2는 min/max
    // 갈래(44.5g절 VC8c)면 closest 색, 아니면 holdout 덮개(VC8e2 — 누적이 아니면 1 × 1 dummy)다.
    bool compute = false;
    bool minMax = false;
    GraphTextureView colorOutput;
    GraphTextureView depthOutput;
    GraphTextureView secondaryOutput;
    GraphTextureView holdoutOutput;
    // 빈 공간 건너뛰기 CS(44.5h절 VC7a)면 참이고 쓰기 slot 0(colorOutput — 앞 깊이)만 쓴다.
    bool emptySpaceSkipping = false;
    uint32 groupsX = 0;
    uint32 groupsY = 0;
};

// 추적 CS 둘의 버퍼 view 이름이다: 메시 pass 이름에서 skin·morph slot 4·5를 지역 안개 볼륨 값·tile
// 목록으로 바꾼다(44.5g절 VC8d — 이름 slot은 여덟뿐이고 추적 CS는 정점 입력이 없어 skin·morph·천을
// 읽지 않는다).
graphics::PipelineBindingNames VolumetricCloudTraceComputeBufferNames() noexcept {
    graphics::PipelineBindingNames names = MeshPassBindingNames();
    names.bufferViews[SkinDataSlot] = VolumetricCloudTraceLocalFogVolumeDataName;
    names.bufferViews[MorphDeltasSlot] = VolumetricCloudTraceLocalFogVolumeTilesName;
    return names;
}

// 추적 CS의 파이프라인 이름 표다: 버퍼 view(VC8d)와 쓰기 slot 0·1(44.5g절 VC8a)·2 holdout 덮개
// (VC8e2).
graphics::PipelineBindingNames VolumetricCloudTraceComputeBindingNames() noexcept {
    graphics::PipelineBindingNames names = VolumetricCloudTraceComputeBufferNames();
    names.writableTextures[0] = VolumetricCloudTraceColorOutputName;
    names.writableTextures[1] = VolumetricCloudTraceDepthOutputName;
    names.writableTextures[2] = VolumetricCloudTraceHoldoutOutputName;
    return names;
}

// min/max 추적 CS의 파이프라인 이름 표다: 쓰기 slot 0 색·1 깊이 넷·2 closest 색(44.5g절 VC8c).
graphics::PipelineBindingNames VolumetricCloudTraceMinMaxComputeBindingNames() noexcept {
    graphics::PipelineBindingNames names = VolumetricCloudTraceComputeBufferNames();
    names.writableTextures[0] = VolumetricCloudTraceColorOutputName;
    names.writableTextures[1] = VolumetricCloudTraceMinMaxDepthOutputName;
    names.writableTextures[2] = VolumetricCloudTraceSecondaryOutputName;
    return names;
}

// 빈 공간 건너뛰기 CS의 파이프라인 이름 표다: 추적 CS 버퍼 view(읽지 않는 지역 안개 자리 포함 —
// 같은 파라미터 구조체)와 쓰기 slot 0 앞 깊이(44.5h절 VC7a).
graphics::PipelineBindingNames VolumetricCloudEmptySpaceSkippingBindingNames() noexcept {
    graphics::PipelineBindingNames names = VolumetricCloudTraceComputeBufferNames();
    names.writableTextures[0] = VolumetricCloudEmptySpaceSkippingOutputName;
    return names;
}

// 형식이 storage 읽기·쓰기(UE typed UAV load)를 모두 갖는가다.
bool StorageReadWrite(graphics::Device& device, graphics::PixelFormat format) noexcept {
    return graphics::HasPixelFormatCaps(device.GetPixelFormatCaps(format),
                                        graphics::PixelFormatCaps::StorageRead |
                                            graphics::PixelFormatCaps::StorageWrite);
}

// 추적 CS 갈래 판정 입력이다(44.5g절 VC8a — 추적 pass와 min/max 판정이 같은 값을 쓴다).
VolumetricCloudComputeSupport VolumetricCloudTraceSupport(graphics::Device& device,
                                                          bool disableCompute, bool computeShader,
                                                          uint32 sampleCount,
                                                          bool targetStorage) noexcept {
    VolumetricCloudComputeSupport support;
    support.disableCompute = disableCompute;
    support.colorStorage = StorageReadWrite(device, VolumetricCloudColorFormat);
    support.depthStorage = StorageReadWrite(device, VolumetricCloudDepthFormat);
    support.computeShader = computeShader;
    support.multisample = sampleCount > 1;
    support.targetStorage = targetStorage;
    support.holdoutStorage =
        graphics::HasPixelFormatCaps(device.GetPixelFormatCaps(VolumetricCloudHoldoutFormat),
                                     graphics::PixelFormatCaps::StorageWrite);
    return support;
}

void ExecuteVolumetricCloudTrace(GraphPassContext& pass,
                                 const VolumetricCloudTraceRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    if (!record.compute) {
        commands.SetViewport(record.viewport);
        commands.SetScissor(record.scissor);
    }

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

    if (record.compute) {
        commands.SetWritableTexture(0, pass.View(record.colorOutput));
        if (!record.emptySpaceSkipping) {
            commands.SetWritableTexture(1, pass.View(record.depthOutput));
            commands.SetWritableTexture(
                2, pass.View(record.minMax ? record.secondaryOutput : record.holdoutOutput));
        }

        commands.Dispatch(record.groupsX, record.groupsY);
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

    // 그림자 맵 추적 PS(44.5d절 VC4 — 같은 거르기)다.
    auto shadow = project_->FindMaterialEntry(
        material.bundleId, VolumetricCloudShadowPixelType.hash, shader::NoVertexInputType);
    if (!shadow) {
        return "the volumetric cloud shadow map shader is missing from the project shader set";
    }

    if (!OpenMaterialPass(*shaders_, vertex.Value(), *project_, shadow.Value(), textureCount,
                          entry.volumetricCloudShadow)) {
        return "volumetric cloud shadow map binding maps could not be built";
    }

    // 추적 CS(44.5g절 VC8a)는 형식이 compute·typed UAV load를 컴파일했을 때만 있다(GLES는 없다 —
    // 그때는 PS 갈래이고 고른 갈래는 추적 pass가 알린다).
    if (auto compute = project_->FindMaterialEntry(
            material.bundleId, VolumetricCloudTraceComputeType.hash, shader::NoVertexInputType)) {
        if (!OpenMaterialComputePass(*project_, compute.Value(),
                                     VolumetricCloudTraceComputeBindingNames(), textureCount,
                                     entry.volumetricCloudCompute)) {
            return "volumetric cloud compute tracing binding maps could not be built";
        }

        entry.hasVolumetricCloudCompute = true;
        // local 광원 퍼뮤테이션(44.5h절 VC7b)은 CS와 함께 컴파일된다 — 없으면 쿠킹 계약 위반이다.
        auto localLights = project_->FindMaterialEntry(
            material.bundleId, VolumetricCloudTraceComputeType.hash, shader::NoVertexInputType,
            VolumetricCloudTraceLocalLightsPermutation);
        if (!localLights) {
            return "the volumetric cloud compute tracing local lights permutation is missing";
        }

        if (!OpenMaterialComputePass(*project_, localLights.Value(),
                                     VolumetricCloudTraceComputeBindingNames(), textureCount,
                                     entry.volumetricCloudComputeLocalLights)) {
            return "volumetric cloud compute tracing local lights binding maps could not be built";
        }
    }

    // min/max 깊이 추적 CS(44.5g절 VC8c — UE FCloudMinAndMaxDepth 퍼뮤테이션)도 같은 조건이다.
    if (auto minMax = project_->FindMaterialEntry(material.bundleId,
                                                  VolumetricCloudTraceMinMaxComputeType.hash,
                                                  shader::NoVertexInputType)) {
        if (!OpenMaterialComputePass(*project_, minMax.Value(),
                                     VolumetricCloudTraceMinMaxComputeBindingNames(), textureCount,
                                     entry.volumetricCloudMinMaxCompute)) {
            return "volumetric cloud min max tracing binding maps could not be built";
        }

        entry.hasVolumetricCloudMinMaxCompute = true;
        auto localLights = project_->FindMaterialEntry(
            material.bundleId, VolumetricCloudTraceMinMaxComputeType.hash,
            shader::NoVertexInputType, VolumetricCloudTraceLocalLightsPermutation);
        if (!localLights) {
            return "the volumetric cloud min max tracing local lights permutation is missing";
        }

        if (!OpenMaterialComputePass(*project_, localLights.Value(),
                                     VolumetricCloudTraceMinMaxComputeBindingNames(), textureCount,
                                     entry.volumetricCloudMinMaxComputeLocalLights)) {
            return "volumetric cloud min max tracing local lights binding maps could not be built";
        }
    }

    // 빈 공간 건너뛰기 CS(44.5h절 VC7a — UE FRenderVolumetricCloudEmptySpaceSkippingCS)도 같은
    // 조건이다.
    if (auto skipping = project_->FindMaterialEntry(
            material.bundleId, VolumetricCloudEmptySpaceSkippingComputeType.hash,
            shader::NoVertexInputType)) {
        if (!OpenMaterialComputePass(*project_, skipping.Value(),
                                     VolumetricCloudEmptySpaceSkippingBindingNames(), textureCount,
                                     entry.volumetricCloudEmptySpaceSkipping)) {
            return "volumetric cloud empty space skipping binding maps could not be built";
        }

        entry.hasVolumetricCloudEmptySpaceSkipping = true;
    }

    entry.hasVolumetricCloud = true;
    entry.hasVolumetricCloudShadow = true;
    return nullptr;
}

bool RendererGpu::VolumetricCloudTraceMinMax(graphics::Device& device,
                                             RenderMaterialId cloudMaterial, uint32 mode,
                                             bool direct, bool disableCompute) noexcept {
    MaterialGpu* material = PrepareMaterial(device, cloudMaterial);
    if (material == nullptr || !material->hasVolumetricCloud) {
        return false;
    }

    // 추적 텍스처 갈래(직접 배치 아님)는 1표본·storage 대상이다.
    const VolumetricCloudComputeSupport support = VolumetricCloudTraceSupport(
        device, disableCompute, material->hasVolumetricCloudCompute, 1u, true);
    return VolumetricCloudTraceUsesMinMaxDepth(mode, direct,
                                               VolumetricCloudTraceUsesCompute(support),
                                               material->hasVolumetricCloudMinMaxCompute);
}

Result<VolumetricCloudTraceTargets> RendererGpu::AddVolumetricCloudTracePass(
    graphics::Device& device, const RenderHandleTable& handles, RenderGraph& graph,
    PipelineCache& cache, Array<ImportedTexture>& importedTextures,
    const MeshPassParameters& sceneParameters, const SharedConstantBindings& bindings,
    RenderMaterialId cloudMaterial, const VolumetricCloudTraceInputs& inputs) noexcept {
    using ResultType = Result<VolumetricCloudTraceTargets>;
    VolumetricCloudTraceTargets targets;
    for (const GraphTexture map : inputs.cloudShadowMaps) {
        if (map.IsNull()) {
            return ResultType::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (inputs.lightData.IsNull() || inputs.shadowAtlas.IsNull() ||
        inputs.virtualShadows.pages.IsNull() || inputs.aerialPerspective.IsNull() ||
        inputs.aerialPerspectiveSeparated.IsNull() || inputs.volumetricFogIntegrated.IsNull() ||
        inputs.transmittanceLut.IsNull() || inputs.localFogVolumeData.IsNull() ||
        inputs.localFogVolumeTiles.IsNull() || (inputs.localLights && inputs.lightGrid.IsNull())) {
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    // 표본 수 > 1은 직접 배치(MSAA 직교 view — 44.5f절 VC6g)만이다.
    if (inputs.sampleCount == 0 || (inputs.sampleCount > 1 && inputs.directSceneColor.IsNull())) {
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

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

    // 직접 배치는 장면 색에 섞는 갈래다(같은 셰이더 — 44.5f절 VC6c2).
    const bool direct = !inputs.directSceneColor.IsNull();
    // CS 갈래(44.5g절 VC8a — UE ShouldUseComputeForCloudTracing)다.
    const VolumetricCloudComputeSupport support = VolumetricCloudTraceSupport(
        device, inputs.disableCompute, material->hasVolumetricCloudCompute, inputs.sampleCount,
        !direct || inputs.directSceneColorStorage);
    const bool compute = VolumetricCloudTraceUsesCompute(support);
    // min/max 갈래(44.5g절 VC8c)는 렌더러가 VolumetricCloudTraceMinMax로 정한 view만이다. 같은
    // 판정이라 어긋나면 호출 계약 위반이다.
    const bool minMax = !inputs.sceneDepthMinMax.IsNull();
    if (minMax && (direct || !compute || !material->hasVolumetricCloudMinMaxCompute)) {
        Log::Error(LogRenderer,
                   "Renderer volumetric cloud min max tracing was requested without the compute "
                   "path or its shader (direct {Direct}, compute {Compute}); the frame fails",
                   static_cast<uint32>(direct), static_cast<uint32>(compute));
        return ResultType::Failure(ErrorCode::InvalidArgument);
    }

    const uint8 path = static_cast<uint8>(compute ? 2u : 1u);
    if (!direct && volumetricCloudTracePath_ != path) {
        volumetricCloudTracePath_ = path;
        Log::Info(
            LogRenderer,
            "Renderer volumetric cloud tracing uses the {Path} (disable_compute {Disable}, "
            "RGBA16Float storage {Color}, RG16Float storage {Depth}, R16Float storage "
            "{Holdout}, compute shader {Shader})",
            compute ? "compute shader" : "pixel shader",
            static_cast<uint32>(support.disableCompute), static_cast<uint32>(support.colorStorage),
            static_cast<uint32>(support.depthStorage), static_cast<uint32>(support.holdoutStorage),
            static_cast<uint32>(support.computeShader));
    }

    // local 광원(44.5h절 VC7b)은 CS 퍼뮤테이션만이다(UE도 PS 퍼뮤테이션이 없다 — ensure).
    const bool localLights =
        VolumetricCloudTraceLocalLightsPermutationId(inputs.localLights, compute) != 0;
    if (inputs.localLights && !compute && !volumetricCloudLocalLightsReported_) {
        volumetricCloudLocalLightsReported_ = true;
        Log::Warning(LogRenderer,
                     "Renderer volumetric cloud local lights sampling needs compute tracing; the "
                     "clouds are traced by the pixel shader without local lights");
    }

    const MaterialPassShaders& shaders =
        minMax    ? (localLights ? material->volumetricCloudMinMaxComputeLocalLights
                                 : material->volumetricCloudMinMaxCompute)
        : compute ? (localLights ? material->volumetricCloudComputeLocalLights
                                 : material->volumetricCloudCompute)
                  : material->volumetricCloud;
    const graphics::ResourceAccess srv =
        compute ? graphics::ResourceAccess::SrvCompute : graphics::ResourceAccess::SrvGraphics;
    auto pipeline = [&]() noexcept {
        if (compute) {
            ComputePipelineRequest request;
            request.set = shaders.computeSet;
            request.computeEntry = shaders.computeEntry;
            request.state.drawConstantBytes = sizeof(MeshDrawConstants);
            request.state.bindings = minMax ? VolumetricCloudTraceMinMaxComputeBindingNames()
                                            : VolumetricCloudTraceComputeBindingNames();
            return cache.FindOrCreate(request);
        }

        GraphicsPipelineRequest request;
        request.set = shaders.vertexSet;
        request.vertexEntry = shaders.vertexEntry;
        request.pixelSet = shaders.pixelSet;
        request.pixelEntry = shaders.pixelEntry;
        request.state.colorTargetCount = VolumetricCloudTraceTargetCount;
        request.state.colorFormats[0] =
            direct ? RendererSceneColorFormat : VolumetricCloudColorFormat;
        request.state.colorFormats[1] = VolumetricCloudDepthFormat;
        if (direct) {
            request.state.blend[0] = VolumetricCloudDirectBlend();
            // MSAA 장면 색이면 픽셀 빈도로 모든 표본에 쓴다(UE도 SceneColor.Target에 바로
            // 그린다 — VolumetricCloudRendering.cpp:2905–2937).
            request.state.sampleCount = inputs.sampleCount;
        }

        request.state.depthStencil.depthTest = false;
        request.state.depthStencil.depthWrite = false;
        request.state.raster.cullMode = graphics::CullMode::None;
        request.state.drawConstantBytes = sizeof(MeshDrawConstants);
        request.state.bindings = MeshPassBindingNames();
        return cache.FindOrCreate(request);
    }();
    auto drawMaterial = graph.Arena().TryNew<MaterialDraw>();
    auto textureBindings = graph.Arena().TryNewArray<MaterialTextureBinding>(
        MaterialTextureBindingCapacity(material->textures.Size()));
    auto pagedBindings = graph.Arena().TryNewArray<MaterialPagedTextureBinding>(
        MaterialPagedTextureBindingCapacity(material->textures.Size()));
    auto* parameters = graph.AllocateParameters<MeshPassParameters>();
    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (!drawMaterial || !textureBindings || !pagedBindings || parameters == nullptr || !failures) {
        return ResultType::Failure(ErrorCode::OutOfMemory);
    }

    GraphPassAccesses accesses(graph);
    bool recorded = pipeline.IsOk();
    uint32 textureCount = 0;
    for (usize index = 0; recorded && index < material->textures.Size(); ++index) {
        // 페이지로 나뉜 텍스처의 slot은 아래 AppendMaterialPagedTextureBindings가 묶는다(48.10절
        // 4).
        if (material->textures[index].IsNull()) {
            continue;
        }

        auto texture = ImportMaterialTexture(device, handles, graph, importedTextures, *material,
                                             index, material->textures[index]);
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

    // SVT는 프레임 0이다(48.10절 4).
    uint32 pagedTextureCount = 0;
    recorded =
        recorded && AppendMaterialPagedTextureBindings(
                        graph, accesses, srv, *material, shaders, 0, textureBindings.Value().Data(),
                        textureCount, pagedBindings.Value().Data(), pagedTextureCount, nullptr)
                        .IsOk();
    if (!recorded) {
        if (!material->recordFailureReported) {
            Log::Error(LogRenderer,
                       "Render material {Index}:{Generation} volumetric cloud tracing could not "
                       "be recorded (pipeline: {Reason}); the volumetric cloud is not drawn",
                       cloudMaterial.slot.index, cloudMaterial.slot.generation,
                       cache.LastFailure().View());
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
    accesses.Texture(inputs.halfDepth, srv)
        .Texture(inputs.distantSkyLightLut, srv)
        .Texture(inputs.skyIrradiance, srv)
        .Texture(inputs.blueNoise, srv);
    // 구름 그림자 맵(44.5d절 VC4b — 그림자 맵 경로, 짝 샘플러 bilinear·clamp)도 이 pass만 묶는다.
    // 두 광원이 같은 검정을 쓰면 접근은 한 번 선언한다.
    parameters->cloudShadowMaps.map0.texture = inputs.cloudShadowMaps[0];
    parameters->cloudShadowMaps.map0.sampler = SamplerOverride::Of(VolumetricCloudSampler());
    parameters->cloudShadowMaps.map1.texture = inputs.cloudShadowMaps[1];
    parameters->cloudShadowMaps.map1.sampler = SamplerOverride::Of(VolumetricCloudSampler());
    accesses.Texture(inputs.cloudShadowMaps[0], srv);
    if (inputs.cloudShadowMaps[1] != inputs.cloudShadowMaps[0]) {
        accesses.Texture(inputs.cloudShadowMaps[1], srv);
    }

    // 대기 광원 0 불투명 그림자(44.5d절 VC4b2)는 광원 데이터의 cascade 칸과 그림자 atlas를 읽는다.
    parameters->forwardLight.lightData.view = inputs.lightData;
    parameters->forwardLight.shadowAtlas.texture = inputs.shadowAtlas;
    parameters->forwardLight.virtualShadowPages.view = inputs.virtualShadows.pages;
    parameters->forwardLight.virtualShadowPool.texture = inputs.virtualShadows.pool;
    accesses.BufferView(inputs.lightData, srv).Texture(inputs.shadowAtlas, srv);
    DeclareVirtualShadowReads(inputs.virtualShadows, srv, accesses);
    // 공중 원근(44.5f절 VC6a)은 view의 카메라 AP 볼륨을 읽는다.
    parameters->aerialPerspectiveVolume.texture = inputs.aerialPerspective;
    parameters->aerialPerspectiveSeparated.texture = inputs.aerialPerspectiveSeparated;
    accesses.Texture(inputs.aerialPerspective, srv).Texture(inputs.aerialPerspectiveSeparated, srv);
    // 추적 안 볼륨 안개(44.5f절 VC6b)다.
    parameters->volumetricFogIntegrated.texture = inputs.volumetricFogIntegrated;
    accesses.Texture(inputs.volumetricFogIntegrated, srv);
    // 표본마다 대기 투과율(44.5f절 VC6f)의 투과율 LUT다.
    parameters->skyTransmittanceLut.texture = inputs.transmittanceLut;
    accesses.Texture(inputs.transmittanceLut, srv);
    // 1/4 min/max 장면 깊이(44.5g절 VC8c)는 min/max 추적 CS만 읽는다.
    if (minMax) {
        parameters->cloudSceneDepthMinMax.texture = inputs.sceneDepthMinMax;
        accesses.Texture(inputs.sceneDepthMinMax, srv);
    }

    // 빈 공간 건너뛰기 앞 깊이(44.5h절 VC7a)는 추적 CS가 읽는다(머티리얼에 출력이 있을 때 — 끄거나
    // 기록하지 못하면 1 × 1 검정, 0이라 건너뛰지 않는다).
    if (compute) {
        GraphTexture startTracing;
        if (VolumetricCloudUsesEmptySpaceSkipping(inputs.emptySpaceSkipping, compute,
                                                  material->hasVolumetricCloudEmptySpaceSkipping)) {
            auto skipped = AddVolumetricCloudEmptySpaceSkippingPass(
                device, handles, graph, cache, importedTextures, sceneParameters, bindings,
                cloudMaterial, *material);
            if (!skipped) {
                return ResultType::Failure(skipped.Error());
            }

            startTracing = skipped.Value();
        }

        if (startTracing.IsNull()) {
            auto black = CreateVolumetricCloudShadowBlackTexture(graph);
            if (!black) {
                return ResultType::Failure(black.Error());
            }

            startTracing = black.Value();
        }

        parameters->cloudStartTracingDistance.texture = startTracing;
        accesses.Texture(startTracing, srv);
    }

    // local 광원 퍼뮤테이션(44.5h절 VC7b)은 광원 격자를 읽는다(광원 데이터는 위에서 묶었다).
    if (localLights) {
        parameters->forwardLight.lightGrid.view = inputs.lightGrid;
        accesses.BufferView(inputs.lightGrid, srv);
    }

    // 추적 안 지역 안개 볼륨(44.5g절 VC8d)은 추적 CS만 읽는다(상수 표지 cloudTraceOutput.y가 꺼지면
    // 읽지 않는다).
    if (compute) {
        parameters->cloudLocalFogVolumeData.view = inputs.localFogVolumeData;
        parameters->cloudLocalFogVolumeTiles.view = inputs.localFogVolumeTiles;
        accesses.BufferView(inputs.localFogVolumeData, srv)
            .BufferView(inputs.localFogVolumeTiles, srv);
    }

    if (!sceneParameters.systemTextures.perlinNoiseGradient.texture.IsNull()) {
        accesses.Texture(sceneParameters.systemTextures.perlinNoiseGradient.texture, srv)
            .Texture(sceneParameters.systemTextures.perlinNoise3D.texture, srv);
    }

    // 머티리얼 공급이 GPU Scene 읽기를 include한다 — 메시 pass처럼 장면 buffer를 선언한다.
    const GraphBufferView sceneBuffers[] = {sceneParameters.sceneResources.instanceData.view,
                                            sceneParameters.sceneResources.instanceIndices.view,
                                            sceneParameters.sceneResources.skinData.view,
                                            sceneParameters.sceneResources.morphDeltas.view,
                                            sceneParameters.sceneResources.clothVertices.view,
                                            sceneParameters.sceneResources.terrainData.view,
                                            sceneParameters.sceneResources.particleData.view};
    for (const GraphBufferView buffer : sceneBuffers) {
        if (!buffer.IsNull()) {
            accesses.BufferView(buffer, srv);
        }
    }

    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(inputs.traceSize.x);
    desc.height = static_cast<uint32>(inputs.traceSize.y);
    // CS 갈래는 쓰기 view로 쓰고 앞 pass가 지운다(44.5g절 VC8a 5항). 직접 배치의 임시 깊이도 쓰기
    // view다(VC8b).
    desc.usage = compute ? graphics::TextureUsage::RenderTarget | graphics::TextureUsage::Storage
                         : graphics::TextureUsage::RenderTarget;
    GraphTexture color = inputs.directSceneColor;
    if (!direct) {
        desc.format = VolumetricCloudColorFormat;
        auto created = graph.CreateTexture(desc, "VolumetricCloudColor");
        if (!created) {
            return ResultType::Failure(created.Error());
        }

        color = created.Value();
    }

    // min/max 갈래의 closest 색이다(44.5g절 VC8c).
    GraphTexture secondary;
    if (minMax) {
        desc.format = VolumetricCloudColorFormat;
        auto created = graph.CreateTexture(desc, "VolumetricCloudSecondary");
        if (!created) {
            return ResultType::Failure(created.Error());
        }

        secondary = created.Value();
    }

    desc.format = minMax ? VolumetricCloudTraceMinMaxDepthFormat : VolumetricCloudDepthFormat;
    // 직접 배치의 임시 깊이 대상은 장면 색과 같은 표본 수다(UE Cloud.DummyDepth NumSamples).
    desc.sampleCount = direct ? inputs.sampleCount : 1u;
    auto depth =
        graph.CreateTexture(desc, direct ? "VolumetricCloudDummyDepth" : "VolumetricCloudDepth");
    if (!depth) {
        return ResultType::Failure(depth.Error());
    }

    // holdout 덮개(44.5g절 VC8e2 — UE OutCloudAlphaHoldout)다. 일반 추적 CS는 쓰기 slot 2를 늘
    // 묶는다: Mode 3 누적이면 추적 크기(지우기 pass가 0으로 지운다 — 묶기가 실패해도 덮개 0),
    // 아니면 1 × 1 dummy(UE DefaultCloudAlphaHoldout — 쓰지 않는다)다.
    const bool holdoutBound = compute && !minMax;
    const bool accumulateHoldout = holdoutBound && !direct && inputs.accumulateHoldout;
    GraphTexture holdout;
    if (holdoutBound) {
        graphics::TextureDesc holdoutDesc;
        holdoutDesc.format = VolumetricCloudHoldoutFormat;
        holdoutDesc.width = accumulateHoldout ? desc.width : 1u;
        holdoutDesc.height = accumulateHoldout ? desc.height : 1u;
        holdoutDesc.usage = accumulateHoldout ? graphics::TextureUsage::RenderTarget |
                                                    graphics::TextureUsage::Storage
                                              : graphics::TextureUsage::Storage;
        auto created =
            graph.CreateTexture(holdoutDesc, accumulateHoldout ? "VolumetricCloudHoldout"
                                                               : "VolumetricCloudHoldoutDummy");
        if (!created) {
            return ResultType::Failure(created.Error());
        }

        holdout = created.Value();
    }

    // 대상을 "구름 없음"((0, 0, 0, 1)·(65504, 65504))으로 지운다 — 묶기가 실패해 그리지 않으면
    // 합성이 장면을 그대로 둔다(44.5b절 개정 421). 직접 배치의 장면 색은 그대로 읽어 섞는다.
    // min/max 갈래는 깊이 넷이 65504이고 closest 색도 (0, 0, 0, 1)이다(UE 시작 값 — 44.5g절 VC8c).
    const float noDepthKm = static_cast<float>(VolumetricCloudNoDepthKm);
    const float minMaxDepthKm = minMax ? noDepthKm : 0.0f;
    const uint32 targetCount =
        minMax ? VolumetricCloudTraceMinMaxTargetCount : VolumetricCloudTraceTargetCount;
    const GraphTexture outputs[VolumetricCloudTraceMinMaxTargetCount] = {color, depth.Value(),
                                                                         secondary};
    const graphics::ClearColor clears[VolumetricCloudTraceMinMaxTargetCount] = {
        graphics::ClearColor{0.0f, 0.0f, 0.0f, 1.0f},
        graphics::ClearColor{noDepthKm, noDepthKm, minMaxDepthKm, minMaxDepthKm},
        graphics::ClearColor{0.0f, 0.0f, 0.0f, 1.0f}};
    // CS 갈래는 지우기 pass(그리기 없음)가 대상을 받는다 — 묶기가 실패해 dispatch하지 않아도
    // 합성이 장면을 그대로 둔다(그래프 기록이 병렬이라 실패 표지를 넘기지 못한다).
    GraphPassAccesses clearAccesses(graph);
    GraphPassAccesses& targetAccesses = compute ? clearAccesses : accesses;
    for (uint32 index = 0; index < targetCount; ++index) {
        GraphColorTarget target;
        target.texture = outputs[index];
        target.load = direct && index == 0 ? GraphLoadAction::Load : GraphLoadAction::Clear;
        target.clear = clears[index];
        targetAccesses.ColorTarget(target);
    }

    if (accumulateHoldout) {
        GraphColorTarget target;
        target.texture = holdout;
        target.load = GraphLoadAction::Clear;
        target.clear = graphics::ClearColor{0.0f, 0.0f, 0.0f, 0.0f};
        clearAccesses.ColorTarget(target);
    }

    GraphTextureView outputViews[VolumetricCloudTraceMinMaxTargetCount];
    if (compute) {
        // 직접 배치(44.5g절 VC8b)는 지우지 않는다: 장면 색을 읽어 섞고, 묶기가 실패해 dispatch하지
        // 않으면 장면 색이 그대로다(임시 깊이는 아무도 읽지 않는다).
        if (!direct) {
            if (auto added = graph.AddPass(VolumetricCloudTraceClearPassName, GraphPassKind::Raster,
                                           GraphPassFlags::None, clearAccesses,
                                           [](GraphPassContext&) noexcept {});
                !added) {
                return ResultType::Failure(added.Error());
            }
        }

        for (uint32 index = 0; index < targetCount; ++index) {
            graphics::TextureViewDesc writeDesc;
            writeDesc.access = graphics::ViewAccess::ReadWrite;
            auto view = graph.CreateTextureView(outputs[index], writeDesc);
            if (!view) {
                return ResultType::Failure(view.Error());
            }

            outputViews[index] = view.Value();
            accesses.TextureView(view.Value(), graphics::ResourceAccess::UavCompute);
        }
    }

    GraphTextureView holdoutView;
    if (holdoutBound) {
        graphics::TextureViewDesc writeDesc;
        writeDesc.access = graphics::ViewAccess::ReadWrite;
        auto view = graph.CreateTextureView(holdout, writeDesc);
        if (!view) {
            return ResultType::Failure(view.Error());
        }

        holdoutView = view.Value();
        accesses.TextureView(holdoutView, graphics::ResourceAccess::UavCompute);
    }

    MaterialDraw& bound = *drawMaterial.Value();
    bound.compute = shaders.compute;
    bound.slotMap = shaders.slotMap;
    bound.resourceMap = shaders.resourceMap.Get();
    bound.textureSamplerSlots = shaders.textureSamplerSlots.View();
    bound.constants = material->constants;
    for (uint32 stage = 0; stage < MaterialStageCount; ++stage) {
        bound.constantSlots[stage] = shaders.constantSlots[stage];
        bound.sharedWrapSlots[stage] = shaders.sharedWrapSlots[stage];
        bound.sharedClampSlots[stage] = shaders.sharedClampSlots[stage];
    }

    bound.textures = textureBindings.Value().Data();
    bound.textureCount = textureCount;
    bound.pagedTextures = pagedBindings.Value().Data();
    bound.pagedTextureCount = pagedTextureCount;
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
    record.compute = compute;
    record.minMax = minMax;
    record.colorOutput = outputViews[0];
    record.depthOutput = outputViews[1];
    record.secondaryOutput = outputViews[2];
    record.holdoutOutput = holdoutView;
    record.groupsX = (static_cast<uint32>(inputs.traceSize.x) + VolumetricCloudTraceGroupSize - 1) /
                     VolumetricCloudTraceGroupSize;
    record.groupsY = (static_cast<uint32>(inputs.traceSize.y) + VolumetricCloudTraceGroupSize - 1) /
                     VolumetricCloudTraceGroupSize;
    const GraphPassKind kind = compute ? GraphPassKind::Compute : GraphPassKind::Raster;
    if (auto added =
            graph.AddPass(VolumetricCloudTracePassName, kind, GraphPassFlags::None, accesses,
                          [record](GraphPassContext& pass) noexcept {
                              ExecuteVolumetricCloudTrace(pass, record);
                          });
        !added) {
        return ResultType::Failure(added.Error());
    }

    if (!direct) {
        targets.color = color;
        targets.depth = depth.Value();
        targets.secondary = secondary;
        if (accumulateHoldout) {
            targets.holdout = holdout;
        }
    }

    return ResultType::Success(targets);
}

Result<GraphTexture> RendererGpu::AddVolumetricCloudEmptySpaceSkippingPass(
    graphics::Device& device, const RenderHandleTable& handles, RenderGraph& graph,
    PipelineCache& cache, Array<ImportedTexture>& importedTextures,
    const MeshPassParameters& sceneParameters, const SharedConstantBindings& bindings,
    RenderMaterialId cloudMaterial, MaterialGpu& material) noexcept {
    using ResultType = Result<GraphTexture>;
    static_assert(VolumetricCloudEmptySpaceSkippingSliceCount == 64,
                  "the empty space skipping shader groups 64 slices (UE ThreadGroupSizeZ)");
    const MaterialPassShaders& shaders = material.volumetricCloudEmptySpaceSkipping;
    ComputePipelineRequest request;
    request.set = shaders.computeSet;
    request.computeEntry = shaders.computeEntry;
    request.state.drawConstantBytes = sizeof(MeshDrawConstants);
    request.state.bindings = VolumetricCloudEmptySpaceSkippingBindingNames();
    auto pipeline = cache.FindOrCreate(request);
    auto drawMaterial = graph.Arena().TryNew<MaterialDraw>();
    auto textureBindings = graph.Arena().TryNewArray<MaterialTextureBinding>(
        MaterialTextureBindingCapacity(material.textures.Size()));
    auto pagedBindings = graph.Arena().TryNewArray<MaterialPagedTextureBinding>(
        MaterialPagedTextureBindingCapacity(material.textures.Size()));
    auto* parameters = graph.AllocateParameters<MeshPassParameters>();
    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (!drawMaterial || !textureBindings || !pagedBindings || parameters == nullptr || !failures) {
        return ResultType::Failure(ErrorCode::OutOfMemory);
    }

    const graphics::ResourceAccess srv = graphics::ResourceAccess::SrvCompute;
    GraphPassAccesses accesses(graph);
    bool recorded = pipeline.IsOk();
    uint32 textureCount = 0;
    for (usize index = 0; recorded && index < material.textures.Size(); ++index) {
        // 페이지로 나뉜 텍스처의 slot은 아래 AppendMaterialPagedTextureBindings가 묶는다(48.10절
        // 4).
        if (material.textures[index].IsNull()) {
            continue;
        }

        auto texture = ImportMaterialTexture(device, handles, graph, importedTextures, material,
                                             index, material.textures[index]);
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

    // SVT는 프레임 0이다(48.10절 4).
    uint32 pagedTextureCount = 0;
    recorded =
        recorded && AppendMaterialPagedTextureBindings(
                        graph, accesses, srv, material, shaders, 0, textureBindings.Value().Data(),
                        textureCount, pagedBindings.Value().Data(), pagedTextureCount, nullptr)
                        .IsOk();
    if (!recorded) {
        if (!material.recordFailureReported) {
            Log::Error(LogRenderer,
                       "Render material {Index}:{Generation} volumetric cloud empty space "
                       "skipping could not be recorded (pipeline: {Reason}); the clouds are traced "
                       "without "
                       "skipping",
                       cloudMaterial.slot.index, cloudMaterial.slot.generation,
                       cache.LastFailure().View());
            material.recordFailureReported = true;
        }

        return ResultType::Success(GraphTexture{});
    }

    // 머티리얼 공급이 읽는 장면 자원은 추적 pass와 같다(장면 파라미터 그대로 — 추적 전용 자리는 이
    // 셰이더가 읽지 않는다).
    *parameters = sceneParameters;
    if (!sceneParameters.systemTextures.perlinNoiseGradient.texture.IsNull()) {
        accesses.Texture(sceneParameters.systemTextures.perlinNoiseGradient.texture, srv)
            .Texture(sceneParameters.systemTextures.perlinNoise3D.texture, srv);
    }

    const GraphBufferView sceneBuffers[] = {sceneParameters.sceneResources.instanceData.view,
                                            sceneParameters.sceneResources.instanceIndices.view,
                                            sceneParameters.sceneResources.skinData.view,
                                            sceneParameters.sceneResources.morphDeltas.view,
                                            sceneParameters.sceneResources.clothVertices.view};
    for (const GraphBufferView buffer : sceneBuffers) {
        if (!buffer.IsNull()) {
            accesses.BufferView(buffer, srv);
        }
    }

    graphics::TextureDesc desc;
    desc.width = VolumetricCloudEmptySpaceSkippingResolution;
    desc.height = VolumetricCloudEmptySpaceSkippingResolution;
    desc.format = VolumetricCloudEmptySpaceSkippingFormat;
    desc.usage = graphics::TextureUsage::Storage;
    auto output = graph.CreateTexture(desc, "VolumetricCloudEmptySpaceSkipping");
    if (!output) {
        return ResultType::Failure(output.Error());
    }

    graphics::TextureViewDesc writeDesc;
    writeDesc.access = graphics::ViewAccess::ReadWrite;
    auto view = graph.CreateTextureView(output.Value(), writeDesc);
    if (!view) {
        return ResultType::Failure(view.Error());
    }

    accesses.TextureView(view.Value(), graphics::ResourceAccess::UavCompute);

    MaterialDraw& bound = *drawMaterial.Value();
    bound.compute = shaders.compute;
    bound.slotMap = shaders.slotMap;
    bound.resourceMap = shaders.resourceMap.Get();
    bound.textureSamplerSlots = shaders.textureSamplerSlots.View();
    bound.constants = material.constants;
    for (uint32 stage = 0; stage < MaterialStageCount; ++stage) {
        bound.constantSlots[stage] = shaders.constantSlots[stage];
        bound.sharedWrapSlots[stage] = shaders.sharedWrapSlots[stage];
        bound.sharedClampSlots[stage] = shaders.sharedClampSlots[stage];
    }

    bound.textures = textureBindings.Value().Data();
    bound.textureCount = textureCount;
    bound.pagedTextures = pagedBindings.Value().Data();
    bound.pagedTextureCount = pagedTextureCount;
    VolumetricCloudTraceRecord record(bindings);
    record.pipeline = pipeline.Value();
    record.material = drawMaterial.Value();
    record.parameters = parameters;
    record.failures = failures.Value();
    record.compute = true;
    record.emptySpaceSkipping = true;
    record.colorOutput = view.Value();
    // 묶음 하나가 칸 하나다(1 × 1 × 64 스레드 — UE GetGroupCount(32 × 32, (1, 1))).
    record.groupsX = VolumetricCloudEmptySpaceSkippingResolution;
    record.groupsY = VolumetricCloudEmptySpaceSkippingResolution;
    if (auto added = graph.AddPass(VolumetricCloudEmptySpaceSkippingPassName,
                                   GraphPassKind::Compute, GraphPassFlags::None, accesses,
                                   [record](GraphPassContext& pass) noexcept {
                                       ExecuteVolumetricCloudTrace(pass, record);
                                   });
        !added) {
        return ResultType::Failure(added.Error());
    }

    return ResultType::Success(output.Value());
}

Result<RendererGpu::VolumetricCloudShadowOutputs> RendererGpu::AddVolumetricCloudShadowPasses(
    graphics::Device& device, const RenderHandleTable& handles, RenderGraph& graph,
    PipelineCache& cache, Array<ImportedTexture>& importedTextures,
    const MeshPassParameters& sceneParameters, const SharedConstantBindings& bindings,
    SceneBuffers& buffers, Array<RenderHandle>& retired, const RenderViewResult& view,
    usize viewIndex, const VolumetricCloudShadowMap (&spaces)[VolumetricCloudShadowMaxLights],
    const bool (&present)[VolumetricCloudShadowMaxLights],
    const VolumetricCloudShadowMap* skyAoSpace) noexcept {
    using ResultType = Result<VolumetricCloudShadowOutputs>;
    VolumetricCloudShadowOutputs outputs;
    MaterialGpu* material = PrepareMaterial(device, view.volumetricCloudMaterial);
    if (material == nullptr || !material->hasVolumetricCloudShadow) {
        // 준비 실패·PS 없음은 추적 pass가 알린다(같은 머티리얼).
        return ResultType::Success(outputs);
    }

    const MaterialPassShaders& shaders = material->volumetricCloudShadow;
    GraphicsPipelineRequest request;
    request.set = shaders.vertexSet;
    request.vertexEntry = shaders.vertexEntry;
    request.pixelSet = shaders.pixelSet;
    request.pixelEntry = shaders.pixelEntry;
    request.state.colorTargetCount = 1;
    request.state.colorFormats[0] = VolumetricCloudShadowFormat;
    request.state.depthStencil.depthTest = false;
    request.state.depthStencil.depthWrite = false;
    request.state.raster.cullMode = graphics::CullMode::None;
    request.state.drawConstantBytes = sizeof(MeshDrawConstants);
    request.state.bindings = MeshPassBindingNames();
    auto pipeline = cache.FindOrCreate(request);
    if (!pipeline) {
        if (!material->recordFailureReported) {
            Log::Error(LogRenderer,
                       "Render material {Index}:{Generation} volumetric cloud shadow map could not "
                       "be recorded (pipeline: {Reason}); the cloud casts no shadow map",
                       view.volumetricCloudMaterial.slot.index,
                       view.volumetricCloudMaterial.slot.generation, cache.LastFailure().View());
            material->recordFailureReported = true;
        }

        return ResultType::Success(outputs);
    }

    // 맵 칸마다(대기 광원 0·1의 그림자 맵, 구름 sky AO 맵 — 44.5e절 VC5b) 같은 추적 PS로
    // 그린다(UE도 같은 PS다).
    for (uint32 slot = 0; slot < VolumetricCloudMapSlots; ++slot) {
        const bool skyAo = slot == VolumetricCloudSkyAoSlot;
        const VolumetricCloudShadowMap* wanted = nullptr;
        if (skyAo) {
            wanted = view.volumetricCloudSkyAo ? skyAoSpace : nullptr;
        } else if (present[slot] && view.volumetricCloudShadowWanted[slot]) {
            wanted = &spaces[slot];
        }

        if (wanted == nullptr || wanted->tracingResolution == 0) {
            continue;
        }

        const VolumetricCloudShadowMap& space = *wanted;
        auto block =
            VolumetricCloudShadowConstantBlock(buffers, viewIndex * VolumetricCloudMapSlots + slot);
        if (!block) {
            return ResultType::Failure(block.Error());
        }

        const VolumetricCloudShadowConstants constants = ComputeVolumetricCloudShadowConstants(
            view.volumetricCloudLayer, space, view.view.cameraLocation);
        if (auto set = block.Value()->SetStruct(constants); !set) {
            return ResultType::Failure(set.Error());
        }

        if (auto committed = block.Value()->Commit(device); !committed) {
            return ResultType::Failure(committed.Error());
        }

        auto shadowBindings = graph.Arena().TryNew<SharedConstantBindings>(bindings);
        auto drawMaterial = graph.Arena().TryNew<MaterialDraw>();
        auto textureBindings = graph.Arena().TryNewArray<MaterialTextureBinding>(
            MaterialTextureBindingCapacity(material->textures.Size()));
        auto pagedBindings = graph.Arena().TryNewArray<MaterialPagedTextureBinding>(
            MaterialPagedTextureBindingCapacity(material->textures.Size()));
        auto* parameters = graph.AllocateParameters<MeshPassParameters>();
        auto failures = graph.Arena().TryNew<uint32>(0u);
        if (!shadowBindings || !drawMaterial || !textureBindings || !pagedBindings ||
            parameters == nullptr || !failures) {
            return ResultType::Failure(ErrorCode::OutOfMemory);
        }

        if (!shadowBindings.Value()->Bind("VolumetricCloudShadow", block.Value())) {
            return ResultType::Failure(ErrorCode::InvalidArgument);
        }

        GraphPassAccesses accesses(graph);
        uint32 textureCount = 0;
        for (usize index = 0; index < material->textures.Size(); ++index) {
            // 페이지로 나뉜 텍스처의 slot은 아래 AppendMaterialPagedTextureBindings가
            // 묶는다(48.10절 4).
            if (material->textures[index].IsNull()) {
                continue;
            }

            auto texture = ImportMaterialTexture(device, handles, graph, importedTextures,
                                                 *material, index, material->textures[index]);
            if (!texture) {
                return ResultType::Failure(texture.Error());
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
        if (auto appended = AppendMaterialPagedTextureBindings(
                graph, accesses, graphics::ResourceAccess::SrvGraphics, *material, shaders, 0,
                textureBindings.Value().Data(), textureCount, pagedBindings.Value().Data(),
                pagedTextureCount, nullptr);
            !appended) {
            return ResultType::Failure(appended.Error());
        }

        *parameters = sceneParameters;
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
                                                sceneParameters.sceneResources.morphDeltas.view,
                                                sceneParameters.sceneResources.clothVertices.view,
                                                sceneParameters.sceneResources.terrainData.view,
                                                sceneParameters.sceneResources.particleData.view};
        for (const GraphBufferView buffer : sceneBuffers) {
            if (!buffer.IsNull()) {
                accesses.BufferView(buffer, graphics::ResourceAccess::SrvGraphics);
            }
        }

        const IntVec2 tracedSize(static_cast<int32>(space.tracingResolution),
                                 static_cast<int32>(space.tracingResolution));
        graphics::TextureDesc desc;
        desc.width = space.tracingResolution;
        desc.height = space.tracingResolution;
        desc.format = VolumetricCloudShadowFormat;
        desc.usage = graphics::TextureUsage::RenderTarget;
        auto traced = graph.CreateTexture(desc, skyAo ? "VolumetricCloudSkyAoTraced"
                                                      : "VolumetricCloudShadowTraced");
        if (!traced) {
            return ResultType::Failure(traced.Error());
        }

        // 묶기가 실패해 그리지 않으면 "그림자 없음"(광학 깊이 0)이다.
        GraphColorTarget target;
        target.texture = traced.Value();
        target.load = GraphLoadAction::Clear;
        target.clear = graphics::ClearColor{0.0f, 0.0f, 0.0f, 0.0f};
        accesses.ColorTarget(target);

        MaterialDraw& bound = *drawMaterial.Value();
        bound.slotMap = shaders.slotMap;
        bound.resourceMap = shaders.resourceMap.Get();
        bound.textureSamplerSlots = shaders.textureSamplerSlots.View();
        bound.constants = material->constants;
        for (uint32 stage = 0; stage < MaterialStageCount; ++stage) {
            bound.constantSlots[stage] = shaders.constantSlots[stage];
            bound.sharedWrapSlots[stage] = shaders.sharedWrapSlots[stage];
            bound.sharedClampSlots[stage] = shaders.sharedClampSlots[stage];
        }

        bound.textures = textureBindings.Value().Data();
        bound.textureCount = textureCount;
        bound.pagedTextures = pagedBindings.Value().Data();
        bound.pagedTextureCount = pagedTextureCount;
        VolumetricCloudTraceRecord record(*shadowBindings.Value());
        record.pipeline = pipeline.Value();
        record.material = drawMaterial.Value();
        record.parameters = parameters;
        record.viewport = graphics::Viewport{0.0f,
                                             0.0f,
                                             static_cast<float>(space.tracingResolution),
                                             static_cast<float>(space.tracingResolution),
                                             0.0f,
                                             1.0f};
        record.scissor =
            graphics::ScissorRect{0, 0, space.tracingResolution, space.tracingResolution};
        record.failures = failures.Value();
        if (auto added = graph.AddPass(VolumetricCloudShadowTracePassName, GraphPassKind::Raster,
                                       GraphPassFlags::None, accesses,
                                       [record](GraphPassContext& pass) noexcept {
                                           ExecuteVolumetricCloudTrace(pass, record);
                                       });
            !added) {
            return ResultType::Failure(added.Error());
        }

        // 그림자 맵: 1/2 추적이면 전체 해상도로 복제하고(UE history 무효 갈래), 공간 필터를
        // 반복한다. capture view(ViewState 없음)는 UE처럼 시간 처리 없이 1/2 추적 결과가 그대로
        // 맵이다(UE :2181–2199 — 44.5f절 VC6c2 리뷰 반영, 개정 453). sky AO 맵: 설정이 켜면 원뿔
        // 필터를 한 번 돌린다(같은 크기 — 44.5e절 VC5b).
        GraphTexture map = traced.Value();
        IntVec2 mapSize = tracedSize;
        if (skyAo) {
            if (view.volumetricCloudSettings.skyAoFiltering) {
                auto filtered = AddVolumetricCloudSkyAoFilterPass(
                    graph, cache, *shaders_, volumetricCloud_, map, space.resolution,
                    ComputeVolumetricCloudSkyAoFilterConstants(view.volumetricCloudLayer,
                                                               view.volumetricCloudSkyAoLight,
                                                               space.resolution));
                if (!filtered) {
                    return ResultType::Failure(filtered.Error());
                }

                map = filtered.Value();
                mapSize = IntVec2(static_cast<int32>(space.resolution),
                                  static_cast<int32>(space.resolution));
            }
        } else if (space.tracingScale > 1 && !view.reflectionCapture) {
            mapSize =
                IntVec2(static_cast<int32>(space.resolution), static_cast<int32>(space.resolution));
            auto expanded = AddVolumetricCloudShadowComputePass(
                graph, cache, *shaders_, volumetricCloud_, VolumetricCloudShadowCompute::Expand,
                map, mapSize);
            if (!expanded) {
                return ResultType::Failure(expanded.Error());
            }

            map = expanded.Value();
        }

        const uint32 iterations =
            skyAo ? 0u
                  : math::Min(view.volumetricCloudSettings.shadowMapSpatialFiltering,
                              VolumetricCloudShadowMapMaxSpatialFiltering);
        for (uint32 iteration = 0; iteration < iterations; ++iteration) {
            const IntVec2 filteredSize = VolumetricCloudShadowFilteredSize(mapSize);
            if (filteredSize.x <= 0 || filteredSize.y <= 0) {
                break;
            }

            auto filtered = AddVolumetricCloudShadowComputePass(
                graph, cache, *shaders_, volumetricCloud_, VolumetricCloudShadowCompute::Filter,
                map, filteredSize);
            if (!filtered) {
                return ResultType::Failure(filtered.Error());
            }

            map = filtered.Value();
            mapSize = filteredSize;
        }

        if (skyAo) {
            outputs.skyAo = map;
        } else {
            outputs.maps[slot] = map;
        }

        // 추적·최종 맵을 export한다(UE VolumetricCloudShadowExtractedRenderTarget — 다음
        // AddScenePasses가 놓는다).
        if (auto reserved = retired.TryReserve(retired.Size() + 2); !reserved) {
            return ResultType::Failure(reserved.Error());
        }

        // 필터가 없으면 최종 맵이 추적 결과다(handle 하나).
        auto exportedTraced = graph.ExportTexture(traced.Value());
        if (!exportedTraced) {
            return ResultType::Failure(exportedTraced.Error());
        }

        RenderHandle exportedMap = exportedTraced.Value();
        if (map != traced.Value()) {
            auto exported = graph.ExportTexture(map);
            if (!exported) {
                (void)retired.TryPushBack(exportedTraced.Value());
                return ResultType::Failure(exported.Error());
            }

            exportedMap = exported.Value();
        }

        const VolumetricCloudShadowEntry entry{
            view.view.id, slot, exportedTraced.Value(), tracedSize, exportedMap, mapSize, space};
        if (auto pushed = buffers.latestVolumetricCloudShadow.TryPushBack(entry); !pushed) {
            (void)retired.TryPushBack(entry.traced);
            if (entry.map != entry.traced) {
                (void)retired.TryPushBack(entry.map);
            }

            return ResultType::Failure(pushed.Error());
        }
    }

    return ResultType::Success(outputs);
}

RendererGpu::VolumetricCloudShadowHandles
RendererGpu::LatestVolumetricCloudShadow(RenderSceneId scene, ViewId view,
                                         uint32 light) const noexcept {
    VolumetricCloudShadowHandles out;
    if (const SceneBuffers* buffers = FindScene(scene)) {
        for (const VolumetricCloudShadowEntry& entry : buffers->latestVolumetricCloudShadow) {
            if (entry.view == view && entry.light == light) {
                out.traced = entry.traced;
                out.tracedSize = entry.tracedSize;
                out.map = entry.map;
                out.mapSize = entry.mapSize;
                out.space = entry.space;
                break;
            }
        }
    }

    return out;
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
                out.secondary = entry.secondary;
                out.minMax = entry.minMax;
                out.mode = entry.mode;
                break;
            }
        }
    }

    return out;
}

} // namespace rocks::render
