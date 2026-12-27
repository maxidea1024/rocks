#include <Renderer/RayTracedGiGpu.h>

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Platform/PlatformMath.h>
#include <RenderBase/ComputeDispatch.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/InstanceCullingGpu.h>
#include <Renderer/RadiaHitLightingGpu.h>
#include <Renderer/RadiaSceneQuality.h>
#include <Renderer/SceneGpuFrame.h>
#include <RendererShaders/RadiaProbeShaderParameters.h>
#include <RendererShaders/RadiaProbeShaderParameters.shaderparams.h>
#include <RendererShaders/RadiaShaderTypes.h>
#include <RendererShaders/RaySceneShaderTypes.h>
#include <Shared/RadiaProbeLayout.h>
#include <Shared/RaySceneLayout.h>

#include "EngineComputeDispatch.h"
#include "PostPassHelpers.h"
#include "RadiaHitLightingPasses.h"
#include "RadiaLightingPasses.h"
#include "RadiaProbePasses.h"
#include "RadiaTraceBindings.h"

namespace rocks::render {

namespace {

TraceScopeName RayTracedGiRaysPassName("Renderer.RayTracedGiRays");
TraceScopeName RayTracedGiTemporalPassName("Renderer.RayTracedGiTemporal");
TraceScopeName RayTracedGiSpatialPassName("Renderer.RayTracedGiSpatial");
TraceScopeName RayTracedGiIntegratePassName("Renderer.RayTracedGiIntegrate");
TraceScopeName RayTracedGiFilterPassName("Renderer.RayTracedGiFilter");

constexpr uint32 RayTracedGiGroup = 8;
// 광선이 1 cm마다 넓어지는 폭이다. 반구를 고르게 채우는 광선이 예순넷일 때 하나가 맡는 원뿔의
// 폭(2 × tan)이다. 맞은 자리에서 텍스처의 mip을 고른다.
constexpr float RayTracedGiConeSpread = 0.357f;
// 픽셀 하나가 표본을 찾는 반경(texel)과 수다(UE r.Lumen.ReSTIRGather.UpsampleKernelSize,
// .UpsampleNumSamples).
constexpr float RayTracedGiGatherRadius = 3.0f;
constexpr uint32 RayTracedGiGatherSamples = 16;
// 이웃 표본의 상한이다(RayTracedGiSpatial.rsf RAY_TRACED_GI_MAX_NEIGHBORS).
constexpr uint32 RayTracedGiMaxNeighbors = 16;

using RayTracedGiRecorder = radia_probe::Recorder<RadiaProbeParameters, RadiaProbeConstants>;

// 표본 텍스처의 짝이다.
struct Reservoirs {
    GraphTexture samples;
    GraphTexture radiance;
};

graphics::PipelineBindingNames RayTracedGiNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = RayHitsName;
    names.bufferViews[1] = RayHitPlacesName;
    names.bufferViews[2] = RayHitLightsName;
    names.bufferViews[3] = RaySceneName;
    names.bufferViews[4] = RayGeometriesName;
    names.bufferViews[5] = RayTrianglesName;
    names.writableBuffers[0] = RayPathsOutputName;
    names.writableBuffers[1] = RayHitLightsOutputName;
    names.writableTextures[2] = RayTracedGiSamplesTargetName;
    names.writableTextures[3] = RayTracedGiRadianceTargetName;
    names.writableTextures[4] = RadiaGatherTargetName;
    return names;
}

bool HasRayTracedGiInputs(const RayTracedGiInputs& inputs) noexcept {
    if (inputs.trace == nullptr) {
        return false;
    }

    const RadiaProbeInputs& trace = *inputs.trace;
    return trace.renderSize.x > 0 && trace.renderSize.y > 0 && trace.bindings != nullptr &&
           !trace.rayScene.binding.scene.IsNull() && trace.hitLighting != nullptr &&
           trace.hitLighting->surfaces != nullptr && trace.hitLighting->shaders != nullptr &&
           trace.hitLighting->shaders->IsOpen() && !trace.skyCube.IsNull() &&
           !trace.sceneDepth.IsNull() && trace.gbufferA.IsNull() == trace.gbufferB.IsNull();
}

bool HasPreviousReservoirs(const RayTracedGiInputs& inputs) noexcept {
    return inputs.settings.temporal && !inputs.previousSamples.IsNull() &&
           !inputs.previousRadiance.IsNull();
}

uint64 RayCountOf(IntVec2 size) noexcept {
    return static_cast<uint64>(size.x) * static_cast<uint64>(size.y);
}

ComputeGroupCount GroupsOver(IntVec2 size) noexcept {
    return ComputeGroupCount{GroupsFor(static_cast<uint32>(size.x), RayTracedGiGroup),
                             GroupsFor(static_cast<uint32>(size.y), RayTracedGiGroup), 1};
}

// CS들이 함께 쓰는 상수다(RayTracing/RayTracedGiCommon.rsh). probeGrid.w와 probeScreen, 표지는
// 부르는 쪽이 정한다.
RadiaProbeConstants MakeRayTracedGiConstants(const RayTracedGiInputs& inputs) noexcept {
    const RadiaProbeInputs& trace = *inputs.trace;
    const IntVec2 size = RayTracedGiSizeOf(trace.renderSize, inputs.settings.downsample);
    RadiaProbeConstants constants{};
    constants.probeGrid =
        shader::ShaderUint4{static_cast<uint32>(size.x), static_cast<uint32>(size.y),
                            math::Max(inputs.settings.downsample, uint32{1}), 0u};
    constants.probeTrace = shader::ShaderUint4{
        0u, 0u, RadiaProbeSequenceOf(trace.settings.probe, inputs.previousFrameNumber),
        RadiaProbeSequenceOf(trace.settings.probe, trace.frameNumber)};
    constants.probeControl = shader::ShaderUint4{0u, radia_trace::FlagsOf(trace), 0u, 0u};
    constants.probeField =
        shader::ShaderFloat4{trace.settings.rayTracing.bias, trace.rayScene.radius,
                             RadiaMaxTraceDistanceOf(trace.settings, trace.quality),
                             trace.settings.rayTracing.normalBias};
    return constants;
}

// 화면의 표면만 채운 자원이다. 없는 입력은 표지가 꺼져 있어 읽지 않는다.
Result<RadiaProbeParameters*>
MakeRayTracedGiParameters(RenderGraph& graph, const RadiaProbeInputs& trace,
                          radia_lighting::GraphViews& views) noexcept {
    using Out = Result<RadiaProbeParameters*>;
    auto* const parameters = graph.AllocateParameters<RadiaProbeParameters>();
    auto fallback = post_pass::AddEmptyTexture(graph, 1, graphics::PixelFormat::RGBA16Float,
                                               "RayTracedGiMissingInput");
    if (parameters == nullptr || !fallback) {
        return Out::Failure(parameters == nullptr ? ErrorCode::OutOfMemory : fallback.Error());
    }

    const auto orFallback = [&](GraphTexture texture) noexcept {
        return texture.IsNull() ? fallback.Value() : texture;
    };
    parameters->sceneDepth.texture = trace.sceneDepth;
    parameters->sceneDepth.sampler = radia_lighting::TexelSampler();
    parameters->gbufferA.view = views.Read(orFallback(trace.gbufferA));
    parameters->gbufferB.view = views.Read(orFallback(trace.gbufferB));
    parameters->gbufferD.view = views.ReadArray(orFallback(trace.gbufferD));
    parameters->sceneVelocity.view = views.Read(orFallback(trace.velocity));
    radia_trace::FillRaySceneBinding(trace.rayScene, *parameters);
    return Out::Success(parameters);
}

Result<Reservoirs> CreateReservoirs(RenderGraph& graph, IntVec2 size) noexcept {
    using Out = Result<Reservoirs>;
    auto samples = post_pass::CreateTexture(graph, size, 1, graphics::PixelFormat::RGBA32Uint,
                                            "RayTracedGiSamples", false);
    auto radiance = post_pass::CreateTexture(graph, size, 1, graphics::PixelFormat::RGBA16Float,
                                             "RayTracedGiRadiance", false);
    if (!samples || !radiance) {
        return Out::Failure(!samples ? samples.Error() : radiance.Error());
    }

    return Out::Success(Reservoirs{samples.Value(), radiance.Value()});
}

// 광선의 방향을 고르고 빛의 자리를 비운다.
Result<void> AddRayTracedGiRays(const SceneGpuFrame& frame, const RayTracedGiShaders& shaders,
                                const RayTracedGiInputs& inputs, IntVec2 size, GraphBuffer paths,
                                GraphBuffer lights) noexcept {
    radia_lighting::GraphViews views(frame.graph);
    auto parameters = MakeRayTracedGiParameters(frame.graph, *inputs.trace, views);
    if (!parameters) {
        return Result<void>::Failure(parameters.Error());
    }

    parameters.Value()->rayPathsOutput.view = views.Write(paths);
    parameters.Value()->rayHitLightsOutput.view = views.Write(lights);
    if (auto made = views.Status(); !made) {
        return made;
    }

    RadiaProbeConstants constants = MakeRayTracedGiConstants(inputs);
    constants.probeScreen = shader::ShaderFloat4{RayTracedGiConeSpread, 0.0f, 0.0f, 0.0f};
    RayTracedGiRecorder recorder(frame, parameters.Value(), constants, *inputs.trace->bindings);
    recorder.Add(shaders.rays, RayTracedGiNames(), RayTracedGiRaysPassName, GroupsOver(size));
    return recorder.Status();
}

// 새 표본을 만들어 지난 프레임의 것과 겨룬다.
Result<Reservoirs> AddRayTracedGiTemporal(const SceneGpuFrame& frame,
                                          const RayTracedGiShaders& shaders,
                                          const RayTracedGiInputs& inputs, IntVec2 size,
                                          const radia_trace::HitStreams& streams) noexcept {
    using Out = Result<Reservoirs>;
    radia_lighting::GraphViews views(frame.graph);
    auto parameters = MakeRayTracedGiParameters(frame.graph, *inputs.trace, views);
    auto made = CreateReservoirs(frame.graph, size);
    // 이력이 없으면 읽지 않는다. 정수 텍스처라 다른 입력과 함께 쓰지 못한다.
    auto missing = post_pass::AddEmptyTexture(frame.graph, 1, graphics::PixelFormat::RGBA32Uint,
                                              "RayTracedGiMissingSamples");
    auto missingRadiance = post_pass::AddEmptyTexture(
        frame.graph, 1, graphics::PixelFormat::RGBA16Float, "RayTracedGiMissingRadiance");
    if (!parameters || !made || !missing || !missingRadiance) {
        return Out::Failure(!parameters ? parameters.Error()
                            : !made     ? made.Error()
                            : !missing  ? missing.Error()
                                        : missingRadiance.Error());
    }

    const bool previous = HasPreviousReservoirs(inputs);
    RadiaProbeParameters& values = *parameters.Value();
    values.rayHits.view = views.Read(streams.hits);
    values.rayHitPlaces.view = views.Read(streams.places);
    values.rayHitLights.view = views.Read(streams.lights);
    values.rayTracedGiPreviousSamples.view =
        views.Read(previous ? inputs.previousSamples : missing.Value());
    values.rayTracedGiPreviousRadiance.view =
        views.Read(previous ? inputs.previousRadiance : missingRadiance.Value());
    values.rayTracedGiSamplesTarget.view = views.Write(made.Value().samples);
    values.rayTracedGiRadianceTarget.view = views.Write(made.Value().radiance);
    if (auto status = views.Status(); !status) {
        return Out::Failure(status.Error());
    }

    RadiaProbeConstants constants = MakeRayTracedGiConstants(inputs);
    constants.probeTrace.x = previous ? RayTracedGiHistory : 0u;
    constants.probeScreen = shader::ShaderFloat4{
        inputs.settings.maxRayIntensity, inputs.settings.temporalDepthThreshold,
        inputs.previousScale, static_cast<float>(inputs.settings.temporalHistory)};
    RayTracedGiRecorder recorder(frame, parameters.Value(), constants, *inputs.trace->bindings);
    recorder.Add(shaders.temporal, RayTracedGiNames(), RayTracedGiTemporalPassName,
                 GroupsOver(size));
    auto added = recorder.Status();
    return added ? Out::Success(made.Value()) : Out::Failure(added.Error());
}

// 이웃의 표본과 되풀이해 겨룬다. 되풀이가 없으면 source 그대로다.
Result<Reservoirs> AddRayTracedGiSpatial(const SceneGpuFrame& frame,
                                         const RayTracedGiShaders& shaders,
                                         const RayTracedGiInputs& inputs, IntVec2 size,
                                         Reservoirs source) noexcept {
    using Out = Result<Reservoirs>;
    const RayTracedGiSettings& settings = inputs.settings;
    const float radius = settings.spatialRadius * static_cast<float>(inputs.trace->renderSize.x) /
                         static_cast<float>(math::Max(settings.downsample, uint32{1}));
    RadiaProbeConstants constants = MakeRayTracedGiConstants(inputs);
    constants.probeGrid.w = math::Min(settings.spatialSamples, RayTracedGiMaxNeighbors);
    constants.probeScreen = shader::ShaderFloat4{
        radius, platform::PlatformMath::Cos(math::DegreesToRadians(settings.spatialNormalAngle)),
        settings.spatialDepthThreshold, 0.0f};
    for (uint32 pass = 0; pass < settings.spatialPasses; ++pass) {
        radia_lighting::GraphViews views(frame.graph);
        auto parameters = MakeRayTracedGiParameters(frame.graph, *inputs.trace, views);
        auto target = CreateReservoirs(frame.graph, size);
        if (!parameters || !target) {
            return Out::Failure(!parameters ? parameters.Error() : target.Error());
        }

        RadiaProbeParameters& values = *parameters.Value();
        values.rayTracedGiSamples.view = views.Read(source.samples);
        values.rayTracedGiRadiance.view = views.Read(source.radiance);
        values.rayTracedGiSamplesTarget.view = views.Write(target.Value().samples);
        values.rayTracedGiRadianceTarget.view = views.Write(target.Value().radiance);
        if (auto status = views.Status(); !status) {
            return Out::Failure(status.Error());
        }

        const bool last = pass + 1 == settings.spatialPasses;
        constants.probeTrace.x = last && settings.visibility ? RayTracedGiVisibility : 0u;
        constants.probeTrace.y = pass;
        RayTracedGiRecorder recorder(frame, parameters.Value(), constants, *inputs.trace->bindings);
        recorder.Add(shaders.spatial, RayTracedGiNames(), RayTracedGiSpatialPassName,
                     GroupsOver(size));
        if (auto added = recorder.Status(); !added) {
            return Out::Failure(added.Error());
        }

        source = target.Value();
    }

    return Out::Success(source);
}

// 픽셀마다 표본을 모은 텍스처(시간 누적 전)다.
Result<GraphTexture> AddRayTracedGiIntegrate(const SceneGpuFrame& frame,
                                             const RayTracedGiShaders& shaders,
                                             const RayTracedGiInputs& inputs,
                                             const Reservoirs& reservoirs) noexcept {
    using Out = Result<GraphTexture>;
    const RadiaProbeInputs& trace = *inputs.trace;
    const int32 rows = trace.gbufferA.IsNull() ? 2 : 3;
    radia_lighting::GraphViews views(frame.graph);
    auto parameters = MakeRayTracedGiParameters(frame.graph, trace, views);
    auto target = post_pass::CreateTexture(
        frame.graph, IntVec2{trace.renderSize.x, trace.renderSize.y * rows}, 1,
        graphics::PixelFormat::RGBA16Float, "RayTracedGiIntegrated", false);
    if (!parameters || !target) {
        return Out::Failure(!parameters ? parameters.Error() : target.Error());
    }

    RadiaProbeParameters& values = *parameters.Value();
    values.rayTracedGiSamples.view = views.Read(reservoirs.samples);
    values.rayTracedGiRadiance.view = views.Read(reservoirs.radiance);
    values.radiaGatherTarget.view = views.Write(target.Value());
    if (auto status = views.Status(); !status) {
        return Out::Failure(status.Error());
    }

    RadiaProbeConstants constants = MakeRayTracedGiConstants(inputs);
    constants.probeGrid.w = RayTracedGiGatherSamples;
    constants.probeScreen = shader::ShaderFloat4{RayTracedGiGatherRadius, 0.0f, 0.0f, 0.0f};
    RayTracedGiRecorder recorder(frame, parameters.Value(), constants, *trace.bindings);
    recorder.Add(shaders.integrate, RayTracedGiNames(), RayTracedGiIntegratePassName,
                 GroupsOver(trace.renderSize));
    auto added = recorder.Status();
    return added ? Out::Success(target.Value()) : Out::Failure(added.Error());
}

// 시간 누적을 마친 것을 이웃 픽셀과 섞는다. 짧은 거리 AO의 칸은 옮기기만 한다.
Result<GraphTexture> AddRayTracedGiFilter(const SceneGpuFrame& frame,
                                          const RayTracedGiShaders& shaders,
                                          const RayTracedGiInputs& inputs,
                                          const RadiaProbeTargets& gathered) noexcept {
    using Out = Result<GraphTexture>;
    const RadiaProbeInputs& trace = *inputs.trace;
    const int32 rows = 2 + (gathered.roughReflection ? 1 : 0) + (gathered.occlusion ? 1 : 0);
    radia_lighting::GraphViews views(frame.graph);
    auto parameters = MakeRayTracedGiParameters(frame.graph, trace, views);
    auto target = post_pass::CreateTexture(
        frame.graph, IntVec2{trace.renderSize.x, trace.renderSize.y * rows}, 1,
        graphics::PixelFormat::RGBA16Float, "RayTracedGiFiltered", false);
    if (!parameters || !target) {
        return Out::Failure(!parameters ? parameters.Error() : target.Error());
    }

    parameters.Value()->radiaGather.view = views.Read(gathered.gather);
    parameters.Value()->radiaGatherTarget.view = views.Write(target.Value());
    if (auto status = views.Status(); !status) {
        return Out::Failure(status.Error());
    }

    RadiaProbeConstants constants = MakeRayTracedGiConstants(inputs);
    constants.probeGrid.w = inputs.settings.filterSamples;
    constants.probeTrace.x = gathered.occlusion ? RayTracedGiOcclusionRow : 0u;
    constants.probeScreen = shader::ShaderFloat4{
        inputs.settings.filterRadius * static_cast<float>(trace.renderSize.x), 0.0f, 0.0f, 0.0f};
    RayTracedGiRecorder recorder(frame, parameters.Value(), constants, *trace.bindings);
    recorder.Add(shaders.filter, RayTracedGiNames(), RayTracedGiFilterPassName,
                 GroupsOver(trace.renderSize));
    auto added = recorder.Status();
    return added ? Out::Success(target.Value()) : Out::Failure(added.Error());
}

// 표본에서 표면 하나의 간접광을 끝까지 구한다.
Result<RayTracedGiSurface> AddRayTracedGiSurface(const SceneGpuFrame& frame,
                                                 const RayTracedGiShaders& shaders,
                                                 const RadiaProbeShaders& probes,
                                                 const RayTracedGiInputs& inputs,
                                                 const Reservoirs& reservoirs) noexcept {
    using Out = Result<RayTracedGiSurface>;
    auto integrated = AddRayTracedGiIntegrate(frame, shaders, inputs, reservoirs);
    if (!integrated) {
        return Out::Failure(integrated.Error());
    }

    auto gathered = AddRadiaGatherTemporalPasses(frame, probes, *inputs.trace, integrated.Value());
    if (!gathered) {
        return Out::Failure(gathered.Error());
    }

    RayTracedGiSurface surface;
    surface.targets = gathered.Value();
    surface.irradiance = gathered.Value().gather;
    if (inputs.settings.filter) {
        auto filtered = AddRayTracedGiFilter(frame, shaders, inputs, gathered.Value());
        if (!filtered) {
            return Out::Failure(filtered.Error());
        }

        surface.irradiance = filtered.Value();
    }

    return Out::Success(surface);
}

} // namespace

Result<void> OpenRayTracedGi(Allocator& allocator, ShaderSet& shaders,
                             const SharedConstantSlotTable& slots,
                             RayTracedGiShaders& out) noexcept {
    struct Request {
        const shader::ShaderTypeName& type;
        RadiaProbeShaderPass& target;
    };

    RayTracedGiShaders opened;
    const graphics::PipelineBindingNames names = RayTracedGiNames();
    const Request requests[] = {{RayTracedGiRaysComputeType, opened.rays},
                                {RayTracedGiTemporalComputeType, opened.temporal},
                                {RayTracedGiSpatialComputeType, opened.spatial},
                                {RayTracedGiIntegrateComputeType, opened.integrate},
                                {RayTracedGiFilterComputeType, opened.filter}};
    for (const Request& request : requests) {
        auto made = radia_trace::OpenRayPass<RadiaProbeParameters>(
            allocator, shaders, slots, request.type, 0, names, request.target);
        if (!made) {
            return made;
        }
    }

    out = Move(opened);
    return Result<void>::Success();
}

bool RayTracedGiFits(const SceneGpuFrame& frame, const RayTracedGiSettings& settings,
                     IntVec2 renderSize) noexcept {
    return radia_trace::FitsHitStreams(
        frame, RayCountOf(RayTracedGiSizeOf(renderSize, settings.downsample)));
}

Result<RayTracedGiTargets> AddRayTracedGiPasses(const SceneGpuFrame& frame,
                                                const RayTracedGiShaders& shaders,
                                                const RadiaProbeShaders& probes,
                                                const RayTracedGiInputs& inputs) noexcept {
    using Out = Result<RayTracedGiTargets>;
    if (!shaders.IsOpen() || !probes.IsOpen() || !HasRayTracedGiInputs(inputs) ||
        !RayTracedGiFits(frame, inputs.settings, inputs.trace->renderSize)) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    const IntVec2 size = RayTracedGiSizeOf(inputs.trace->renderSize, inputs.settings.downsample);
    const uint64 rays = RayCountOf(size);
    auto streams = radia_trace::CreateHitStreams(frame.graph, rays);
    auto paths = radia_lighting::CreateRawBuffer(
        frame.graph, rays * (RayPathBytes / sizeof(uint32)), "RayTracedGiPaths");
    if (!streams || !paths) {
        return Out::Failure(!streams ? streams.Error() : paths.Error());
    }

    if (auto added =
            AddRayTracedGiRays(frame, shaders, inputs, size, paths.Value(), streams.Value().lights);
        !added) {
        return Out::Failure(added.Error());
    }

    radia_trace::DiffusePathRequest request;
    request.paths = paths.Value();
    request.rays = rays;
    request.bounces = inputs.bounces;
    request.begin = inputs.trace->settings.rayTracing.bias;
    if (auto added = radia_trace::AddDiffusePaths(frame, *inputs.trace, streams.Value(), request);
        !added) {
        return Out::Failure(added.Error());
    }

    auto kept = AddRayTracedGiTemporal(frame, shaders, inputs, size, streams.Value());
    if (!kept) {
        return Out::Failure(kept.Error());
    }

    auto chosen = AddRayTracedGiSpatial(frame, shaders, inputs, size, kept.Value());
    if (!chosen) {
        return Out::Failure(chosen.Error());
    }

    auto surface = AddRayTracedGiSurface(frame, shaders, probes, inputs, chosen.Value());
    if (!surface) {
        return Out::Failure(surface.Error());
    }

    RayTracedGiTargets targets;
    targets.surface = surface.Value();
    targets.samples = kept.Value().samples;
    targets.radiance = kept.Value().radiance;
    targets.chosenSamples = chosen.Value().samples;
    targets.chosenRadiance = chosen.Value().radiance;
    return Out::Success(targets);
}

Result<RayTracedGiSurface> AddRayTracedGiSurfacePasses(const SceneGpuFrame& frame,
                                                       const RayTracedGiShaders& shaders,
                                                       const RadiaProbeShaders& probes,
                                                       const RayTracedGiInputs& inputs,
                                                       const RayTracedGiTargets& first) noexcept {
    if (!shaders.IsOpen() || !probes.IsOpen() || !HasRayTracedGiInputs(inputs) ||
        first.chosenSamples.IsNull() || first.chosenRadiance.IsNull()) {
        return Result<RayTracedGiSurface>::Failure(ErrorCode::InvalidArgument);
    }

    return AddRayTracedGiSurface(frame, shaders, probes, inputs,
                                 Reservoirs{first.chosenSamples, first.chosenRadiance});
}

} // namespace rocks::render
