#include <Renderer/RadiaProbeGpu.h>

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <RenderBase/ComputeDispatch.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/InstanceCullingGpu.h>
#include <Renderer/RadiaWorldProbeGpu.h>
#include <Renderer/SceneGpuFrame.h>
#include <Renderer/SkyLightGpu.h>
#include <RendererShaders/RadiaProbeShaderParameters.h>
#include <RendererShaders/RadiaProbeShaderParameters.shaderparams.h>
#include <RendererShaders/RadiaShaderTypes.h>
#include <RendererShaders/RaySceneShaderTypes.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <Shared/RadiaLightingLayout.h>
#include <Shared/RadiaProbeLayout.h>
#include <Shared/RadiaWorldProbeLayout.h>

#include "DistanceFieldBindings.h"
#include "EngineComputeDispatch.h"
#include "PostPassHelpers.h"
#include "RadiaLightingPasses.h"
#include "RadiaProbePasses.h"
#include "RadiaRayBindings.h"
#include "RadiaHitLightingPasses.h"
#include "RadiaTraceBindings.h"

namespace rocks::render {

namespace {

TraceScopeName RadiaProbeClearPassName("Renderer.RadiaProbeClear");
TraceScopeName RadiaProbePlacePassName("Renderer.RadiaProbePlace");
TraceScopeName RadiaProbeAdaptivePassName("Renderer.RadiaProbeAdaptive");
TraceScopeName RadiaProbeArgumentsPassName("Renderer.RadiaProbeArguments");
TraceScopeName RadiaProbePlaceExtraPassName("Renderer.RadiaProbePlaceExtra");
TraceScopeName RadiaProbeRaysPassName("Renderer.RadiaProbeRays");
TraceScopeName RadiaProbeScreenTracePassName("Renderer.RadiaProbeScreenTrace");
TraceScopeName RadiaProbeCompactPassName("Renderer.RadiaProbeCompact");
TraceScopeName RadiaProbeFieldTracePassName("Renderer.RadiaProbeFieldTrace");
TraceScopeName RadiaProbeRayTracePassName("Renderer.RadiaProbeRayTrace");
TraceScopeName RadiaProbeRayRecordPassName("Renderer.RadiaProbeRayRecord");
TraceScopeName RadiaProbeRayResolvePassName("Renderer.RadiaProbeRayResolve");
TraceScopeName RadiaProbeCompositePassName("Renderer.RadiaProbeComposite");
TraceScopeName RadiaProbeFilterPassName("Renderer.RadiaProbeFilter");
TraceScopeName RadiaProbeIrradiancePassName("Renderer.RadiaProbeIrradiance");
TraceScopeName RadiaProbeRoughPassName("Renderer.RadiaProbeRough");
TraceScopeName RadiaProbeIntegratePassName("Renderer.RadiaProbeIntegrate");
TraceScopeName RadiaShortRangeOcclusionPassName("Renderer.RadiaShortRangeOcclusion");
TraceScopeName RadiaShortRangeRayOcclusionPassName("Renderer.RadiaShortRangeRayOcclusion");
TraceScopeName RadiaGatherTemporalPassName("Renderer.RadiaGatherTemporal");

// thread 하나가 probe나 광선 하나인 CS와, 타일 하나인 CS의 묶음 크기다.
constexpr uint32 RadiaProbeLinearGroup = 64;
constexpr uint32 RadiaProbeTileGroup = 8;
// 짧은 거리 AO의 광선 수를 늘리는 모으기 품질이다(UE LumenShortRangeAOHardwareRayTracing.cpp).
constexpr float RadiaOcclusionFineQuality = 2.0f;
constexpr float RadiaOcclusionFinestQuality = 6.0f;
using RadiaProbeRecorder = radia_probe::Recorder<RadiaProbeParameters, RadiaProbeConstants>;

// 읽는 버퍼의 이름은 CS마다 열여섯, 쓰는 자원의 이름은 여덟까지다. 그래서 거리장을 추적하는 쪽과
// 나머지를 나누고, 나머지를 놓는 쪽, 추적하는 쪽, 모으는 쪽으로 나눈다.
graphics::PipelineBindingNames RadiaProbeReadNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = RadiaProbeCountsName;
    names.bufferViews[1] = RadiaProbePixelsName;
    names.bufferViews[2] = RadiaWorldProbeTableName;
    names.bufferViews[3] = RadiaWorldProbeCellsName;
    return names;
}

graphics::PipelineBindingNames RadiaProbePlaceNames() noexcept {
    graphics::PipelineBindingNames names = RadiaProbeReadNames();
    names.writableTextures[0] = RadiaProbePositionTargetName;
    names.writableTextures[1] = RadiaProbeNormalTargetName;
    names.writableBuffers[2] = RadiaProbeCountsTargetName;
    names.writableBuffers[3] = RadiaProbePixelsTargetName;
    names.writableBuffers[4] = RadiaProbeHeadersTargetName;
    names.writableBuffers[5] = RadiaProbeArgumentsTargetName;
    names.writableTextures[6] = RadiaProbeRayInfoTargetName;
    return names;
}

graphics::PipelineBindingNames RadiaProbeGatherNames() noexcept {
    graphics::PipelineBindingNames names = RadiaProbeReadNames();
    names.writableTextures[0] = RadiaProbeRadianceTargetName;
    names.writableTextures[1] = RadiaProbeMovingTargetName;
    names.writableTextures[2] = RadiaProbeIrradianceTargetName;
    names.writableTextures[3] = RadiaProbeRoughTargetName;
    return names;
}

graphics::PipelineBindingNames RadiaGatherNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = RadiaProbeHeadersName;
    names.bufferViews[1] = RadiaProbePixelsName;
    names.bufferViews[2] = RaySceneName;
    names.bufferViews[3] = RayGeometriesName;
    names.bufferViews[4] = RayTrianglesName;
    names.writableTextures[0] = RadiaGatherTargetName;
    names.writableTextures[1] = RadiaSceneDepthTargetName;
    names.writableTextures[2] = RadiaOcclusionTargetName;
    return names;
}

// 결과와, 그것을 만드는 동안만 쓰는 자원이다.
struct RadiaProbeWork {
    RadiaProbeTargets targets;
    // 필터가 번갈아 쓴다.
    GraphTexture filtered[2];
    // 시간 누적 전의 확산 간접광이다. 이미 있으면 다시 구하지 않는다.
    GraphTexture integrated;
    // 시간 누적 전의 짧은 거리 AO다. 구하지 않으면 null이다.
    GraphTexture occlusion;
    GraphBuffer remainingCounts;
    GraphBuffer remainingRays;
    GraphBuffer remainingArguments;
};

bool HasRadiaProbeInputs(const RadiaProbeInputs& inputs) noexcept {
    return inputs.renderSize.x > 0 && inputs.renderSize.y > 0 && !inputs.layout.IsEmpty() &&
           inputs.layout.maxProbes >= inputs.layout.TileCount() &&
           !inputs.globalField.pageObjects.IsNull() && !inputs.meshFields.objects.IsNull() &&
           !inputs.meshFields.gpuRowObjects.IsNull() && !inputs.scene.cards.IsNull() &&
           !inputs.surface.depth.IsNull() && inputs.surface.size != 0 &&
           !inputs.lighting.final.IsNull() && !inputs.feedback.board.IsNull() &&
           inputs.bindings != nullptr && !inputs.skyCube.IsNull() && !inputs.blueNoise.IsNull() &&
           !inputs.sceneDepth.IsNull() && !inputs.closestHzb.IsNull() &&
           !inputs.furthestHzb.IsNull() && inputs.gbufferA.IsNull() == inputs.gbufferB.IsNull();
}

bool HasPreviousProbes(const RadiaProbeHistory& previous) noexcept {
    return !previous.probePosition.IsNull() && !previous.probeRadiance.IsNull();
}

bool HasPreviousGather(const RadiaProbeInputs& inputs) noexcept {
    return inputs.settings.probe.temporal && !inputs.previous.gather.IsNull() &&
           !inputs.previous.sceneDepth.IsNull();
}

bool UsesRadiaOcclusion(const RadiaProbeInputs& inputs) noexcept {
    return inputs.settings.occlusion.enabled && inputs.quality.ambientOcclusionIntensity > 0.0f;
}

// 짧은 거리 AO의 texel 하나의 픽셀 수(1이나 2)다. 누적하지 않으면 줄인 자국이 보인다.
int32 RadiaOcclusionFactorOf(const RadiaProbeInputs& inputs) noexcept {
    const bool reduced = inputs.settings.probe.temporal && inputs.settings.occlusion.downsample > 1;
    return reduced ? 2 : 1;
}

IntVec2 RadiaOcclusionSizeOf(const RadiaProbeInputs& inputs) noexcept {
    const int32 factor = RadiaOcclusionFactorOf(inputs);
    return IntVec2{(inputs.renderSize.x + factor - 1) / factor,
                   (inputs.renderSize.y + factor - 1) / factor};
}

// 확산 간접광의 크기다. 앞면과 뒷면, 거친 반사, 짧은 거리 AO를 위아래로 둔다.
IntVec2 RadiaGatherSizeOf(IntVec2 renderSize, bool rough, bool occlusion) noexcept {
    return IntVec2{renderSize.x, renderSize.y * (2 + (rough ? 1 : 0) + (occlusion ? 1 : 0))};
}

// 짧은 거리 AO를 찾는 픽셀 하나의 광선 수다(UE
// LumenShortRangeAOHardwareRayTracing.cpp와 같은 품질에서 는다).
float RadiaOcclusionRaysOf(const RadiaProbeInputs& inputs) noexcept {
    const float quality = inputs.quality.finalGatherQuality;
    return quality >= RadiaOcclusionFinestQuality ? 16.0f
           : quality >= RadiaOcclusionFineQuality ? 8.0f
                                                  : 4.0f;
}

// 이웃과 섞는 횟수다.
uint32 RadiaProbeFilterPassesOf(const RadiaProbeSettings& settings) noexcept {
    return settings.spatialFilter ? settings.spatialFilterPasses : 0;
}

struct RadiaProbeTextureRequest {
    GraphTexture* target;
    IntVec2 size;
    graphics::PixelFormat format;
    const char* name;
    bool wanted = true;
};

Result<void> CreateRequestedTextures(RenderGraph& graph,
                                     Span<const RadiaProbeTextureRequest> requests) noexcept {
    for (const RadiaProbeTextureRequest& request : requests) {
        if (!request.wanted) {
            continue;
        }

        auto made =
            post_pass::CreateTexture(graph, request.size, 1, request.format, request.name, false);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        *request.target = made.Value();
    }

    return Result<void>::Success();
}

// 표면 하나의 간접광과, 그것을 만드는 동안만 쓰는 텍스처다. work.targets의 occlusion과
// roughReflection을 먼저 정해 둔다.
Result<void> CreateRadiaGatherTextures(RenderGraph& graph, const RadiaProbeInputs& inputs,
                                       RadiaProbeWork& work) noexcept {
    RadiaProbeTargets& out = work.targets;
    const RadiaProbeTextureRequest requests[] = {
        {&out.gather, RadiaGatherSizeOf(inputs.renderSize, out.roughReflection, out.occlusion),
         graphics::PixelFormat::RGBA16Float, "RadiaGather"},
        {&work.integrated, RadiaGatherSizeOf(inputs.renderSize, out.roughReflection, false),
         graphics::PixelFormat::RGBA16Float, "RadiaGatherIntegrated", work.integrated.IsNull()},
        {&work.occlusion, RadiaOcclusionSizeOf(inputs), graphics::PixelFormat::RGBA16Float,
         "RadiaShortRangeOcclusion", out.occlusion}};
    return CreateRequestedTextures(graph, requests);
}

Result<void> CreateRadiaProbeTextures(RenderGraph& graph, const RadiaProbeInputs& inputs,
                                      RadiaProbeWork& work) noexcept {
    RadiaProbeTargets& out = work.targets;
    const IntVec2 probes = inputs.layout.ProbeAtlasSize();
    const IntVec2 rays = inputs.layout.RayAtlasSize();
    const uint32 filterPasses = RadiaProbeFilterPassesOf(inputs.settings.probe);
    const RadiaProbeTextureRequest requests[] = {
        {&out.position, probes, graphics::PixelFormat::RGBA32Float, "RadiaProbePosition"},
        {&out.normal, probes, graphics::PixelFormat::RGBA8Unorm, "RadiaProbeNormal"},
        {&out.rayInfo, rays, graphics::PixelFormat::R32Uint, "RadiaProbeRayInfo"},
        {&out.traceRadiance, rays, graphics::PixelFormat::RGBA16Float, "RadiaProbeTraceRadiance"},
        {&out.hits, rays, graphics::PixelFormat::R32Uint, "RadiaProbeHits"},
        {&out.radiance, rays, graphics::PixelFormat::RGBA16Float, "RadiaProbeRadiance"},
        {&out.moving, probes, graphics::PixelFormat::R16Float, "RadiaProbeMoving"},
        {&out.irradiance, inputs.layout.IrradianceAtlasSize(), graphics::PixelFormat::RGBA16Float,
         "RadiaProbeIrradiance"},
        {&out.rough, inputs.layout.IrradianceAtlasSize(), graphics::PixelFormat::RGBA16Float,
         "RadiaProbeRough", out.roughReflection},
        {&out.sceneDepth, inputs.renderSize, graphics::PixelFormat::R32Float, "RadiaSceneDepth"},
        {&work.filtered[0], rays, graphics::PixelFormat::RGBA16Float, "RadiaProbeFiltered0",
         filterPasses > 0},
        {&work.filtered[1], rays, graphics::PixelFormat::RGBA16Float, "RadiaProbeFiltered1",
         filterPasses > 1}};
    if (auto made = CreateRequestedTextures(graph, requests); !made) {
        return made;
    }

    return CreateRadiaGatherTextures(graph, inputs, work);
}

Result<void> CreateRadiaProbeBuffers(RenderGraph& graph, const RadiaProbeLayout& layout,
                                     RadiaProbeWork& out) noexcept {
    struct Request {
        GraphBuffer* target;
        uint64 uints;
        const char* name;
        bool indirect;
    };

    const Request requests[] = {
        {&out.targets.counts, 1, "RadiaProbeCounts", false},
        {&out.targets.pixels, layout.maxProbes, "RadiaProbePixels", false},
        {&out.targets.headers, layout.TileCount(), "RadiaProbeHeaders", false},
        {&out.targets.arguments, RadiaProbeArgumentBytes / sizeof(uint32), "RadiaProbeArguments",
         true},
        {&out.remainingCounts, 1, "RadiaRemainingCounts", false},
        {&out.remainingRays, layout.MaxRays() * (RadiaProbeRemainingBytes / sizeof(uint32)),
         "RadiaRemainingRays", false},
        {&out.remainingArguments, RadiaLightingArgumentsBytes / sizeof(uint32),
         "RadiaRemainingArguments", true}};
    for (const Request& request : requests) {
        auto made =
            radia_lighting::CreateRawBuffer(graph, request.uints, request.name, request.indirect);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        *request.target = made.Value();
    }

    return Result<void>::Success();
}

// CS들이 함께 쓰는 자원이다. CS마다 자원 지도가 자기가 쓰는 것만 고른다. fallback은 없는 입력의
// 자리다(표지가 꺼져 있어 읽지 않는다).
Result<const RadiaProbeParameters*>
MakeRadiaProbeParameters(RenderGraph& graph, const RadiaProbeInputs& inputs,
                         const RadiaProbeWork& work,
                         const RadiaWorldProbeBinding& worldProbes) noexcept {
    using Out = Result<const RadiaProbeParameters*>;
    auto* parameters = graph.AllocateParameters<RadiaProbeParameters>();
    auto fallback = post_pass::AddEmptyTexture(graph, 1, graphics::PixelFormat::RGBA16Float,
                                               "RadiaProbeMissingInput");
    if (parameters == nullptr || !fallback) {
        return Out::Failure(parameters == nullptr ? ErrorCode::OutOfMemory : fallback.Error());
    }

    const auto orFallback = [&](GraphTexture texture) noexcept {
        return texture.IsNull() ? fallback.Value() : texture;
    };
    const RadiaProbeTargets& targets = work.targets;
    radia_lighting::GraphViews views(graph);
    radia_trace::FillInputs(inputs, worldProbes, fallback.Value(), views, *parameters);
    parameters->radiaProbePosition.view = views.Read(targets.position);
    parameters->radiaProbeNormal.view = views.Read(targets.normal);
    parameters->radiaProbeCounts.view = views.Read(targets.counts);
    parameters->radiaProbePixels.view = views.Read(targets.pixels);
    parameters->radiaProbeRayInfo.view = views.Read(targets.rayInfo);
    parameters->radiaProbeHits.view = views.Read(targets.hits);
    parameters->radiaRemainingCounts.view = views.Read(work.remainingCounts);
    parameters->radiaRemainingRays.view = views.Read(work.remainingRays);
    parameters->radiaPreviousProbePosition.view =
        views.Read(orFallback(inputs.previous.probePosition));
    parameters->radiaPreviousProbeRadiance.view =
        views.Read(orFallback(inputs.previous.probeRadiance));
    parameters->radiaProbePositionTarget.view = views.Write(targets.position);
    parameters->radiaProbeNormalTarget.view = views.Write(targets.normal);
    parameters->radiaProbeCountsTarget.view = views.Write(targets.counts);
    parameters->radiaProbePixelsTarget.view = views.Write(targets.pixels);
    parameters->radiaProbeHeadersTarget.view = views.Write(targets.headers);
    parameters->radiaProbeArgumentsTarget.view = views.Write(targets.arguments);
    parameters->radiaProbeRayInfoTarget.view = views.Write(targets.rayInfo);
    parameters->radiaProbeRadianceTarget.view = views.Write(targets.traceRadiance);
    parameters->radiaProbeHitsTarget.view = views.Write(targets.hits);
    parameters->radiaRemainingCountsTarget.view = views.Write(work.remainingCounts);
    parameters->radiaRemainingRaysTarget.view = views.Write(work.remainingRays);
    auto made = views.Status();
    return made ? Out::Success(parameters) : Out::Failure(made.Error());
}

RadiaProbeConstants MakeRadiaProbeConstants(const RadiaProbeInputs& inputs) noexcept {
    const RadiaProbeSettings& probe = inputs.settings.probe;
    const RadiaProbeLayout& layout = inputs.layout;
    const uint32 sequence = RadiaProbeSequenceOf(probe, inputs.frameNumber);
    const IntVec2 jitter = layout.JitterOf(sequence);
    const bool screenTraces = probe.screenTraces && inputs.quality.finalGatherScreenTraces;
    uint32 flags = radia_trace::FlagsOf(inputs);
    flags |= probe.importanceSampling ? RadiaProbeFlagImportance : 0u;
    flags |= HasPreviousProbes(inputs.previous) ? RadiaProbeFlagPreviousProbes : 0u;
    flags |= HasPreviousGather(inputs) ? RadiaProbeFlagPreviousGather : 0u;
    flags |= HasPreviousGather(inputs) && inputs.previous.occlusion
                 ? RadiaProbeFlagPreviousOcclusion
                 : 0u;
    RadiaProbeConstants constants = radia_trace::MakeConstants(inputs);
    constants.probeGrid = shader::ShaderUint4{layout.width, layout.height,
                                              layout.height + layout.extraRows, layout.tileSize};
    constants.probeTrace = shader::ShaderUint4{layout.rays, static_cast<uint32>(jitter.x),
                                               static_cast<uint32>(jitter.y), sequence};
    constants.probeControl = shader::ShaderUint4{
        layout.maxProbes, flags, screenTraces ? probe.screenIterations : 0u, inputs.surface.size};
    constants.probeScreen = shader::ShaderFloat4{
        probe.screenThickness, probe.historyDepthThickness,
        RadiaMaxTraceDistanceOf(inputs.settings, inputs.quality), probe.minTracePdf};
    return constants;
}

// 모으는 CS들의 자원이다. source의 빛을 읽어 target에 쓴다(조도 CS는 target을 쓰지 않는다).
Result<const RadiaProbeParameters*> MakeRadiaProbeGatherParameters(RenderGraph& graph,
                                                                   const RadiaProbeInputs& inputs,
                                                                   const RadiaProbeTargets& targets,
                                                                   GraphTexture source,
                                                                   GraphTexture target) noexcept {
    using Out = Result<const RadiaProbeParameters*>;
    auto* parameters = graph.AllocateParameters<RadiaProbeParameters>();
    if (parameters == nullptr) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    radia_lighting::GraphViews views(graph);
    parameters->radiaProbeNoise.view = views.Read(inputs.blueNoise);
    parameters->radiaProbePosition.view = views.Read(targets.position);
    parameters->radiaProbeCounts.view = views.Read(targets.counts);
    parameters->radiaProbePixels.view = views.Read(targets.pixels);
    parameters->radiaProbeRayInfo.view = views.Read(targets.rayInfo);
    parameters->radiaProbeHits.view = views.Read(targets.hits);
    parameters->radiaProbeRadiance.view = views.Read(source);
    parameters->radiaProbeMoving.view = views.Read(targets.moving);
    if (!target.IsNull()) {
        parameters->radiaProbeRadianceTarget.view = views.Write(target);
    }

    parameters->radiaProbeMovingTarget.view = views.Write(targets.moving);
    parameters->radiaProbeIrradianceTarget.view = views.Write(targets.irradiance);
    if (targets.roughReflection) {
        parameters->radiaProbeRoughTarget.view = views.Write(targets.rough);
    }

    auto made = views.Status();
    return made ? Out::Success(parameters) : Out::Failure(made.Error());
}

// 배치의 수는 타일 수에서 시작하고, 남은 광선의 수는 0에서 시작한다. 더 놓지 않으면 머리도 0이다.
Result<void> AddRadiaProbeClears(RenderGraph& graph, const RadiaProbeInputs& inputs,
                                 const RadiaProbeWork& work) noexcept {
    radia_lighting::GraphViews views(graph);
    const GraphBufferView counts[] = {views.Write(work.targets.counts)};
    const GraphBufferView zeros[] = {views.Write(work.remainingCounts),
                                     views.Write(work.targets.headers)};
    if (auto made = views.Status(); !made) {
        return made;
    }

    if (auto cleared =
            engine_compute::AddRawClear(graph, counts, inputs.layout.TileCount(),
                                        RadiaProbeClearPassName, "The Radia probe count");
        !cleared) {
        return cleared;
    }

    return engine_compute::AddRawClear(graph, zeros, 0u, RadiaProbeClearPassName,
                                       "The Radia probe lists");
}

// 추적한 빛을 모으고 섞어 조도로 바꾼다.
Result<void> AddRadiaProbeGatherPasses(const SceneGpuFrame& frame, const RadiaProbeShaders& shaders,
                                       const RadiaProbeInputs& inputs,
                                       const RadiaProbeWork& work) noexcept {
    const RadiaProbeSettings& settings = inputs.settings.probe;
    const graphics::PipelineBindingNames names = RadiaProbeGatherNames();
    RadiaProbeConstants constants = MakeRadiaProbeConstants(inputs);
    constants.probeScreen = shader::ShaderFloat4{
        settings.maxRayIntensity, math::DegreesToRadians(settings.spatialFilterMaxHitAngle),
        settings.spatialFilterPositionScale, RadiaProbeRoughBlend(inputs.layout.rays)};
    const auto add = [&](const RadiaProbeShaderPass& pass, TraceScopeName& name, uint64 offset,
                         GraphTexture source, GraphTexture target) noexcept -> Result<void> {
        auto parameters =
            MakeRadiaProbeGatherParameters(frame.graph, inputs, work.targets, source, target);
        if (!parameters) {
            return Result<void>::Failure(parameters.Error());
        }

        RadiaProbeRecorder recorder(frame, parameters.Value(), constants, *inputs.bindings);
        recorder.Add(pass, names, name, ComputeGroupCount{},
                     engine_compute::IndirectGroups{work.targets.arguments, offset});
        return recorder.Status();
    };
    if (auto added = add(shaders.composite, RadiaProbeCompositePassName, RadiaProbeGroupArguments,
                         work.targets.traceRadiance, work.targets.radiance);
        !added) {
        return added;
    }

    GraphTexture source = work.targets.radiance;
    const uint32 filterPasses = RadiaProbeFilterPassesOf(settings);
    for (uint32 pass = 0; pass < filterPasses; ++pass) {
        const GraphTexture target = work.filtered[pass % 2];
        if (auto added = add(shaders.filter, RadiaProbeFilterPassName, RadiaProbeRayArguments,
                             source, target);
            !added) {
            return added;
        }

        source = target;
    }

    if (work.targets.roughReflection) {
        if (auto added = add(shaders.rough, RadiaProbeRoughPassName, RadiaProbeGroupArguments,
                             source, GraphTexture{});
            !added) {
            return added;
        }
    }

    return add(shaders.irradiance, RadiaProbeIrradiancePassName, RadiaProbeGroupArguments, source,
               GraphTexture{});
}

// 픽셀마다 읽는 CS(target은 시간 누적 전의 것)와 시간 누적 CS(target은 결과), 짧은 거리 AO CS의
// 자원이다.
Result<const RadiaProbeParameters*> MakeRadiaGatherParameters(RenderGraph& graph,
                                                              const RadiaProbeInputs& inputs,
                                                              const RadiaProbeWork& work,
                                                              GraphTexture target) noexcept {
    using Out = Result<const RadiaProbeParameters*>;
    auto* parameters = graph.AllocateParameters<RadiaProbeParameters>();
    auto fallback = post_pass::AddEmptyTexture(graph, 1, graphics::PixelFormat::RGBA16Float,
                                               "RadiaGatherMissingInput");
    if (parameters == nullptr || !fallback) {
        return Out::Failure(parameters == nullptr ? ErrorCode::OutOfMemory : fallback.Error());
    }

    // 없는 입력은 표지가 꺼져 있어 읽지 않는다.
    const auto orFallback = [&](GraphTexture texture) noexcept {
        return texture.IsNull() ? fallback.Value() : texture;
    };
    const RadiaProbeTargets& targets = work.targets;
    radia_lighting::GraphViews views(graph);
    parameters->sceneDepth.texture = inputs.sceneDepth;
    parameters->sceneDepth.sampler = radia_lighting::TexelSampler();
    parameters->gbufferA.view = views.Read(orFallback(inputs.gbufferA));
    parameters->gbufferB.view = views.Read(orFallback(inputs.gbufferB));
    parameters->sceneVelocity.view = views.Read(orFallback(inputs.velocity));
    parameters->radiaFurthestHzb.view = views.Read(inputs.furthestHzb);
    parameters->radiaProbeNoise.view = views.Read(inputs.blueNoise);
    // probe는 픽셀마다 읽는 CS만 쓴다. 광선 추적 GI에는 없다.
    if (!targets.position.IsNull()) {
        parameters->radiaProbePosition.view = views.Read(targets.position);
        parameters->radiaProbePixels.view = views.Read(targets.pixels);
        parameters->radiaProbeMoving.view = views.Read(targets.moving);
        parameters->radiaProbeHeaders.view = views.Read(targets.headers);
        parameters->radiaProbeIrradiance.texture = targets.irradiance;
        parameters->radiaProbeIrradiance.sampler =
            post_pass::BilinearSampler(graphics::AddressMode::Clamp);
        parameters->radiaProbeRough.texture = orFallback(targets.rough);
        parameters->radiaProbeRough.sampler =
            post_pass::BilinearSampler(graphics::AddressMode::Clamp);
    }

    parameters->gbufferD.view = views.ReadArray(orFallback(inputs.gbufferD));
    parameters->radiaGather.view = views.Read(work.integrated);
    parameters->radiaOcclusion.view = views.Read(orFallback(work.occlusion));
    const bool previous = HasPreviousGather(inputs);
    parameters->radiaPreviousGather.view =
        views.Read(previous ? inputs.previous.gather : fallback.Value());
    parameters->radiaPreviousSceneDepth.view =
        views.Read(previous ? inputs.previous.sceneDepth : fallback.Value());
    parameters->radiaGatherTarget.view = views.Write(target);
    parameters->radiaSceneDepthTarget.view = views.Write(targets.sceneDepth);
    radia_trace::FillRaySceneBinding(inputs.rayScene, *parameters);
    if (!work.occlusion.IsNull()) {
        parameters->radiaOcclusionTarget.view = views.Write(work.occlusion);
    }

    auto made = views.Status();
    return made ? Out::Success(parameters) : Out::Failure(made.Error());
}

// 픽셀마다 읽고, 짧은 거리 AO를 찾고, 지난 프레임과 섞는다.
Result<void> AddRadiaGatherPasses(const SceneGpuFrame& frame, const RadiaProbeShaders& shaders,
                                  const RadiaProbeInputs& inputs,
                                  const RadiaProbeWork& work) noexcept {
    struct Step {
        const RadiaProbeShaderPass& pass;
        TraceScopeName& name;
        GraphTexture target;
        shader::ShaderFloat4 screen;
        IntVec2 size;
        bool wanted = true;
    };

    const RadiaProbeSettings& settings = inputs.settings.probe;
    const RadiaOcclusionSettings& occlusion = inputs.settings.occlusion;
    const bool occludes = work.targets.occlusion;
    // 닿는 거리(픽셀)는 probe 간격의 두 배다. probe가 나타내지 못하는 크기까지다.
    const float reach = 2.0f * static_cast<float>(inputs.layout.tileSize);
    const RadiaRayTracingSettings& rays = inputs.settings.rayTracing;
    const bool tracesRays = radia_trace::TracesRays(
        rays, inputs.rayScene, shaders.rayOcclusion.shader, rays.shortRangeOcclusion);
    const Step steps[] = {
        {shaders.integrate, RadiaProbeIntegratePassName, work.integrated,
         shader::ShaderFloat4{RadiaGatherJitterWidth(inputs.quality.finalGatherQuality), 0.0f, 0.0f,
                              0.0f},
         inputs.renderSize, !work.targets.position.IsNull()},
        {shaders.occlusion, RadiaShortRangeOcclusionPassName, work.occlusion,
         shader::ShaderFloat4{static_cast<float>(occlusion.slices),
                              static_cast<float>(occlusion.steps), reach,
                              1.0f / math::Max(occlusion.foregroundFraction, 1.0e-3f)},
         RadiaOcclusionSizeOf(inputs), occludes && !tracesRays},
        {shaders.rayOcclusion, RadiaShortRangeRayOcclusionPassName, work.occlusion,
         shader::ShaderFloat4{RadiaOcclusionRaysOf(inputs), rays.normalBias, reach, 0.0f},
         RadiaOcclusionSizeOf(inputs), occludes && tracesRays},
        {shaders.temporal, RadiaGatherTemporalPassName, work.targets.gather,
         shader::ShaderFloat4{
             RadiaGatherFrameLimit(settings, inputs.quality.finalGatherLightingUpdateSpeed),
             settings.temporalDistanceThreshold,
             1.0f / math::Max(settings.temporalMovingFraction, 1.0e-3f),
             settings.temporalFastUpdate},
         inputs.renderSize}};
    const graphics::PipelineBindingNames names = RadiaGatherNames();
    RadiaProbeConstants constants = MakeRadiaProbeConstants(inputs);
    // 이 pass들은 지난 장면 색을 읽지 않는다. 그 자리에 AO의 상수를 넘긴다
    // (Radia/RadiaOcclusionCommon.rsh).
    constants.probePreviousColor =
        shader::ShaderFloat4{occludes ? static_cast<float>(RadiaOcclusionFactorOf(inputs)) : 0.0f,
                             occlusion.neighborhoodClamp,
                             math::Clamp(inputs.quality.ambientOcclusionIntensity, 0.0f, 1.0f),
                             occlusion.foregroundPower};
    for (const Step& step : steps) {
        if (!step.wanted) {
            continue;
        }

        auto parameters = MakeRadiaGatherParameters(frame.graph, inputs, work, step.target);
        if (!parameters) {
            return Result<void>::Failure(parameters.Error());
        }

        constants.probeScreen = step.screen;
        RadiaProbeRecorder recorder(frame, parameters.Value(), constants, *inputs.bindings);
        recorder.Add(
            step.pass, names, step.name,
            ComputeGroupCount{GroupsFor(static_cast<uint32>(step.size.x), RadiaProbeTileGroup),
                              GroupsFor(static_cast<uint32>(step.size.y), RadiaProbeTileGroup), 1});
        if (auto added = recorder.Status(); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 화면에서 끝나지 않은 광선을 잇는다. 광선 추적 장면이 있으면 그것을, 없으면 거리장을 추적한다.
Result<void> AddRadiaRemainingTrace(const SceneGpuFrame& frame, const RadiaProbeShaders& shaders,
                                    const RadiaProbeInputs& inputs, const RadiaProbeWork& work,
                                    const RadiaProbeParameters& parameters,
                                    const RadiaProbeConstants& constants) noexcept {
    const RadiaRayTracingSettings& rayTracing = inputs.settings.rayTracing;
    if (radia_trace::ProbesTraceRays(inputs, shaders.rayTrace, rayTracing.probes)) {
        const radia_trace::RayTraceRequest request{
            shaders.rayTrace,
            RadiaProbeRayTracePassName,
            RadiaProbeRayRecordPassName,
            RadiaProbeRayResolvePassName,
            work.remainingArguments,
            inputs.layout.MaxRays(),
            ProbesShadeHits(RadiaRayLightingOf(rayTracing, inputs.quality)),
            {}};
        return radia_trace::AddRayTracePasses(frame, inputs, parameters, constants, request);
    }

    const graphics::PipelineBindingNames names = radia_trace::TraceNames(radia_trace::FieldNames());
    RadiaProbeRecorder recorder(frame, &parameters, constants, *inputs.bindings);
    recorder.Add(shaders.fieldTrace, names, RadiaProbeFieldTracePassName, ComputeGroupCount{},
                 engine_compute::IndirectGroups{work.remainingArguments, 0});
    return recorder.Status();
}

Result<void> AddRadiaProbeDispatches(const SceneGpuFrame& frame, const RadiaProbeShaders& shaders,
                                     const RadiaLightingShaders& lighting,
                                     const RadiaProbeInputs& inputs,
                                     const RadiaProbeWork& work) noexcept {
    auto worldProbes = radia_trace::MakeEmptyWorldProbes(frame.graph);
    if (!worldProbes) {
        return Result<void>::Failure(worldProbes.Error());
    }

    auto parameters = MakeRadiaProbeParameters(frame.graph, inputs, work, worldProbes.Value());
    if (!parameters) {
        return Result<void>::Failure(parameters.Error());
    }

    const RadiaProbeLayout& layout = inputs.layout;
    const RadiaProbeConstants constants = MakeRadiaProbeConstants(inputs);
    const graphics::PipelineBindingNames placeNames = RadiaProbePlaceNames();
    const graphics::PipelineBindingNames traceNames =
        radia_trace::TraceNames(RadiaProbeReadNames());
    const GraphBuffer arguments = work.targets.arguments;
    RadiaProbeRecorder recorder(frame, parameters.Value(), constants, *inputs.bindings);
    recorder.Add(shaders.place, placeNames, RadiaProbePlacePassName,
                 WrapGroupCount(GroupsFor(layout.TileCount(), RadiaProbeLinearGroup)));
    const bool extra = layout.maxProbes > layout.TileCount();
    if (extra) {
        recorder.Add(shaders.adaptive, placeNames, RadiaProbeAdaptivePassName,
                     ComputeGroupCount{GroupsFor(layout.width, RadiaProbeTileGroup),
                                       GroupsFor(layout.height, RadiaProbeTileGroup), 1});
    }

    recorder.Add(shaders.arguments, placeNames, RadiaProbeArgumentsPassName,
                 ComputeGroupCount{1, 1, 1});
    if (extra) {
        recorder.Add(shaders.placeExtra, placeNames, RadiaProbePlaceExtraPassName,
                     ComputeGroupCount{},
                     engine_compute::IndirectGroups{arguments, RadiaProbeExtraArguments});
    }

    // 화면 probe가 읽을 world probe를 고친 뒤 광선을 고른다.
    if (inputs.settings.worldProbe.enabled && inputs.worldProbes != nullptr) {
        if (auto added = recorder.Status(); !added) {
            return added;
        }

        auto updated = inputs.worldProbes->Record(frame, lighting, inputs, work.targets);
        if (!updated) {
            return Result<void>::Failure(updated.Error());
        }

        parameters = MakeRadiaProbeParameters(frame.graph, inputs, work, updated.Value());
        if (!parameters) {
            return Result<void>::Failure(parameters.Error());
        }

        recorder.SetParameters(parameters.Value());
    }

    recorder.Add(shaders.rays, placeNames, RadiaProbeRaysPassName, ComputeGroupCount{},
                 engine_compute::IndirectGroups{arguments, RadiaProbeGroupArguments});
    recorder.Add(shaders.screenTrace, traceNames, RadiaProbeScreenTracePassName,
                 ComputeGroupCount{},
                 engine_compute::IndirectGroups{arguments, RadiaProbeRayArguments});
    recorder.Add(shaders.compact, traceNames, RadiaProbeCompactPassName, ComputeGroupCount{},
                 engine_compute::IndirectGroups{arguments, RadiaProbeRayArguments});
    if (auto added = recorder.Status(); !added) {
        return added;
    }

    radia_lighting::ArgumentsRequest remaining;
    remaining.counts = work.remainingCounts;
    remaining.target = work.remainingArguments;
    remaining.count = 1;
    if (auto added = radia_lighting::AddArgumentsPass(frame, lighting, remaining); !added) {
        return added;
    }

    return AddRadiaRemainingTrace(frame, shaders, inputs, work, *parameters.Value(), constants);
}

} // namespace

Result<void> OpenRadiaProbes(Allocator& allocator, ShaderSet& shaders,
                             const SharedConstantSlotTable& slots,
                             RadiaProbeShaders& out) noexcept {
    struct Request {
        const shader::ShaderTypeName& type;
        uint32 permutation;
        graphics::PipelineBindingNames names;
        RadiaProbeShaderPass* target;
    };

    RadiaProbeShaders opened;
    const graphics::PipelineBindingNames place = RadiaProbePlaceNames();
    const graphics::PipelineBindingNames trace = radia_trace::TraceNames(RadiaProbeReadNames());
    const graphics::PipelineBindingNames field = radia_trace::TraceNames(radia_trace::FieldNames());
    const graphics::PipelineBindingNames gather = RadiaProbeGatherNames();
    const graphics::PipelineBindingNames screen = RadiaGatherNames();
    const Request requests[] = {{RadiaProbePlaceComputeType, 0, place, &opened.place},
                                {RadiaProbePlaceComputeType, 1, place, &opened.placeExtra},
                                {RadiaProbeAdaptiveComputeType, 0, place, &opened.adaptive},
                                {RadiaProbeArgumentsComputeType, 0, place, &opened.arguments},
                                {RadiaProbeRaysComputeType, 0, place, &opened.rays},
                                {RadiaProbeScreenTraceComputeType, 0, trace, &opened.screenTrace},
                                {RadiaProbeCompactComputeType, 0, trace, &opened.compact},
                                {RadiaProbeFieldTraceComputeType, 0, field, &opened.fieldTrace},
                                {RadiaProbeCompositeComputeType, 0, gather, &opened.composite},
                                {RadiaProbeFilterComputeType, 0, gather, &opened.filter},
                                {RadiaProbeIrradianceComputeType, 0, gather, &opened.irradiance},
                                {RadiaProbeRoughComputeType, 0, gather, &opened.rough},
                                {RadiaProbeIntegrateComputeType, 0, screen, &opened.integrate},
                                {RadiaShortRangeOcclusionComputeType, 0, screen, &opened.occlusion},
                                {RadiaGatherTemporalComputeType, 0, screen, &opened.temporal}};
    for (const Request& request : requests) {
        auto made = radia_probe::OpenPass<RadiaProbeParameters>(allocator, shaders, slots,
                                                                request.type, request.permutation,
                                                                request.names, *request.target);
        if (!made) {
            return made;
        }
    }

    if (auto rays = radia_trace::OpenRayTracePasses<RadiaProbeParameters>(
            allocator, shaders, slots, RadiaProbeRayTraceComputeType, radia_trace::RayNames(),
            opened.rayTrace);
        !rays) {
        return rays;
    }

    if (auto rays = radia_trace::OpenRayPass<RadiaProbeParameters>(
            allocator, shaders, slots, RadiaShortRangeRayOcclusionComputeType, 0, screen,
            opened.rayOcclusion);
        !rays) {
        return rays;
    }

    out = Move(opened);
    return Result<void>::Success();
}

Result<RadiaProbeTargets> AddRadiaProbePasses(const SceneGpuFrame& frame,
                                              const RadiaProbeShaders& shaders,
                                              const RadiaLightingShaders& lighting,
                                              const RadiaProbeInputs& inputs) noexcept {
    using Out = Result<RadiaProbeTargets>;
    if (!shaders.IsOpen() || !lighting.IsOpen() || !HasRadiaProbeInputs(inputs)) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    RadiaProbeWork work;
    work.targets.layout = inputs.layout;
    work.targets.occlusion = UsesRadiaOcclusion(inputs);
    work.targets.roughReflection = !inputs.gbufferA.IsNull();
    if (auto made = CreateRadiaProbeTextures(frame.graph, inputs, work); !made) {
        return Out::Failure(made.Error());
    }

    if (auto made = CreateRadiaProbeBuffers(frame.graph, inputs.layout, work); !made) {
        return Out::Failure(made.Error());
    }

    if (auto cleared = AddRadiaProbeClears(frame.graph, inputs, work); !cleared) {
        return Out::Failure(cleared.Error());
    }

    if (auto traced = AddRadiaProbeDispatches(frame, shaders, lighting, inputs, work); !traced) {
        return Out::Failure(traced.Error());
    }

    if (auto gathered = AddRadiaProbeGatherPasses(frame, shaders, inputs, work); !gathered) {
        return Out::Failure(gathered.Error());
    }

    auto added = AddRadiaGatherPasses(frame, shaders, inputs, work);
    return added ? Out::Success(work.targets) : Out::Failure(added.Error());
}

Result<GraphTexture> AddRadiaSurfaceGatherPasses(const SceneGpuFrame& frame,
                                                 const RadiaProbeShaders& shaders,
                                                 const RadiaProbeInputs& inputs,
                                                 const RadiaProbeTargets& probes) noexcept {
    using Out = Result<GraphTexture>;
    if (!shaders.IsOpen() || !HasRadiaProbeInputs(inputs) || inputs.gbufferA.IsNull() ||
        !probes.roughReflection || probes.position.IsNull()) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    // probe의 텍스처를 그대로 읽고 간접광만 새로 만든다. 선형 깊이는 같은 값을 다시 쓴다.
    RadiaProbeWork work;
    work.targets = probes;
    if (auto made = CreateRadiaGatherTextures(frame.graph, inputs, work); !made) {
        return Out::Failure(made.Error());
    }

    auto added = AddRadiaGatherPasses(frame, shaders, inputs, work);
    return added ? Out::Success(work.targets.gather) : Out::Failure(added.Error());
}

Result<RadiaProbeTargets> AddRadiaGatherTemporalPasses(const SceneGpuFrame& frame,
                                                       const RadiaProbeShaders& shaders,
                                                       const RadiaProbeInputs& inputs,
                                                       GraphTexture integrated) noexcept {
    using Out = Result<RadiaProbeTargets>;
    if (!shaders.IsOpen() || integrated.IsNull() || inputs.layout.IsEmpty() ||
        inputs.renderSize.x <= 0 || inputs.renderSize.y <= 0 || inputs.bindings == nullptr ||
        inputs.sceneDepth.IsNull() || inputs.furthestHzb.IsNull() || inputs.blueNoise.IsNull() ||
        inputs.gbufferA.IsNull() != inputs.gbufferB.IsNull()) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    RadiaProbeWork work;
    work.integrated = integrated;
    work.targets.occlusion = UsesRadiaOcclusion(inputs);
    work.targets.roughReflection = !inputs.gbufferA.IsNull();
    auto depth =
        post_pass::CreateTexture(frame.graph, inputs.renderSize, 1, graphics::PixelFormat::R32Float,
                                 "RadiaSceneDepth", false);
    if (!depth) {
        return Out::Failure(depth.Error());
    }

    work.targets.sceneDepth = depth.Value();
    if (auto made = CreateRadiaGatherTextures(frame.graph, inputs, work); !made) {
        return Out::Failure(made.Error());
    }

    auto added = AddRadiaGatherPasses(frame, shaders, inputs, work);
    return added ? Out::Success(work.targets) : Out::Failure(added.Error());
}

} // namespace rocks::render
