#include <Renderer/RadiaReflectionGpu.h>

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/RadiaSceneQuality.h>
#include <Renderer/SceneGpuFrame.h>
#include <RendererShaders/RadiaProbeShaderParameters.h>
#include <RendererShaders/RadiaProbeShaderParameters.shaderparams.h>
#include <RendererShaders/RadiaShaderTypes.h>
#include <Shared/RadiaLightingLayout.h>
#include <Shared/RadiaProbeLayout.h>

#include "EngineComputeDispatch.h"
#include "PostPassHelpers.h"
#include "RadiaLightingPasses.h"
#include "RadiaProbePasses.h"
#include "RadiaHitLightingPasses.h"
#include "RadiaTraceBindings.h"

namespace rocks::render {

namespace {

TraceScopeName RadiaReflectionClearPassName("Renderer.RadiaReflectionClear");
TraceScopeName RadiaReflectionTilesPassName("Renderer.RadiaReflectionTiles");
TraceScopeName RadiaReflectionRaysPassName("Renderer.RadiaReflectionRays");
TraceScopeName RadiaReflectionScreenTracePassName("Renderer.RadiaReflectionScreenTrace");
TraceScopeName RadiaReflectionCompactPassName("Renderer.RadiaReflectionCompact");
TraceScopeName RadiaReflectionFieldTracePassName("Renderer.RadiaReflectionFieldTrace");
TraceScopeName RadiaReflectionRayTracePassName("Renderer.RadiaReflectionRayTrace");
TraceScopeName RadiaReflectionRayRecordPassName("Renderer.RadiaReflectionRayRecord");
TraceScopeName RadiaReflectionRayResolvePassName("Renderer.RadiaReflectionRayResolve");
TraceScopeName RadiaReflectionResolvePassName("Renderer.RadiaReflectionResolve");
TraceScopeName RadiaReflectionTemporalPassName("Renderer.RadiaReflectionTemporal");
TraceScopeName RadiaReflectionSpatialPassName("Renderer.RadiaReflectionSpatial");
TraceScopeName RadiaSceneDepthPassName("Renderer.RadiaSceneDepth");

// 잡음의 프레임 번호가 되풀이하는 길이다.
constexpr uint64 RadiaReflectionSequence = 1024;
constexpr float RadiaReflectionMinFade = 1.0e-3f;
// 모든 거칠기가 옅어짐 1이 되는 상한이다.
constexpr float RadiaReflectionAnyRoughness = 2.0f;

// RadiaSceneDepth.rsf의 묶음 한 변의 픽셀 수다.
constexpr uint32 RadiaSceneDepthGroup = 8;

using RadiaReflectionRecorder = radia_probe::Recorder<RadiaProbeParameters, RadiaProbeConstants>;

graphics::PipelineBindingNames RadiaReflectionReadNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = RadiaReflectionTilesName;
    names.bufferViews[1] = RadiaReflectionTileCountsName;
    return names;
}

// 추적하지 않는 CS들의 이름이다. 쓰는 자원이 여덟이라 추적하는 쪽과 나눈다.
graphics::PipelineBindingNames RadiaReflectionScreenNames() noexcept {
    graphics::PipelineBindingNames names = RadiaReflectionReadNames();
    names.writableBuffers[0] = RadiaReflectionTilesTargetName;
    names.writableBuffers[1] = RadiaReflectionTileCountsTargetName;
    names.writableTextures[2] = RadiaReflectionRaysTargetName;
    names.writableTextures[3] = RadiaReflectionRayDepthTargetName;
    names.writableTextures[4] = RadiaReflectionResolvedTargetName;
    names.writableTextures[5] = RadiaReflectionAccumulatedTargetName;
    names.writableTextures[6] = RadiaReflectionFramesTargetName;
    names.writableTextures[7] = RadiaReflectionLayerTargetName;
    return names;
}

graphics::PipelineBindingNames RadiaSceneDepthNames() noexcept {
    graphics::PipelineBindingNames names;
    names.writableTextures[0] = RadiaSceneDepthTargetName;
    return names;
}

// 결과와, 그것을 만드는 동안만 쓰는 자원이다.
struct RadiaReflectionWork {
    RadiaReflectionTargets targets;
    GraphTexture rays;
    GraphTexture radiance;
    GraphTexture resolved;
    GraphBuffer tiles;
    GraphBuffer tileCounts;
    GraphBuffer tileArguments;
    GraphBuffer remainingCounts;
    GraphBuffer remainingRays;
    GraphBuffer remainingArguments;
};

// 하드웨어 광선으로 추적하는가다. 아니면 거리장을 추적한다.
bool ReflectionsTraceRays(const RadiaProbeInputs& trace,
                          const RadiaReflectionShaders& shaders) noexcept {
    return radia_trace::ProbesTraceRays(trace, shaders.rayTrace,
                                        trace.settings.rayTracing.reflections);
}

bool HasReflectionFields(const RadiaProbeInputs& trace) noexcept {
    return !trace.globalField.pageObjects.IsNull() && !trace.meshFields.objects.IsNull() &&
           !trace.meshFields.gpuRowObjects.IsNull();
}

bool HasRadiaReflectionInputs(const RadiaReflectionInputs& inputs,
                              const RadiaReflectionShaders& shaders) noexcept {
    if (inputs.trace == nullptr) {
        return false;
    }

    const RadiaProbeInputs& trace = *inputs.trace;
    return trace.renderSize.x > 0 && trace.renderSize.y > 0 &&
           inputs.bufferSize.x >= trace.renderSize.x && inputs.bufferSize.y >= trace.renderSize.y &&
           inputs.previousReflection.IsNull() == inputs.previousFrames.IsNull() &&
           inputs.surface.gbufferA.IsNull() == inputs.surface.IsNull() &&
           inputs.surface.gbufferB.IsNull() == inputs.surface.IsNull() &&
           (HasReflectionFields(trace) || ReflectionsTraceRays(trace, shaders)) &&
           !trace.scene.cards.IsNull() && !trace.surface.depth.IsNull() &&
           trace.surface.size != 0 && !trace.lighting.final.IsNull() &&
           !trace.feedback.board.IsNull() && trace.bindings != nullptr && !trace.skyCube.IsNull() &&
           !trace.blueNoise.IsNull() && !trace.sceneDepth.IsNull() && !trace.closestHzb.IsNull() &&
           !trace.gbufferA.IsNull() && !trace.gbufferB.IsNull();
}

bool HasPreviousReflection(const RadiaReflectionInputs& inputs) noexcept {
    return inputs.trace->settings.reflection.temporal && !inputs.previousReflection.IsNull() &&
           !inputs.previousDepth.IsNull();
}

Result<void> CreateRadiaReflectionResources(RenderGraph& graph, const RadiaReflectionInputs& inputs,
                                            RadiaReflectionWork& work) noexcept {
    struct TextureRequest {
        GraphTexture* target;
        IntVec2 size;
        graphics::PixelFormat format;
        const char* name;
    };

    struct BufferRequest {
        GraphBuffer* target;
        uint64 uints;
        const char* name;
        bool indirect;
    };

    using graphics::PixelFormat;
    RadiaReflectionTargets& out = work.targets;
    const IntVec2 traced = out.layout.traceSize;
    const IntVec2 view = inputs.trace->renderSize;
    const TextureRequest textures[] = {
        {&work.rays, traced, PixelFormat::RGBA16Float, "RadiaReflectionRays"},
        {&out.rayDepth, traced, PixelFormat::R32Float, "RadiaReflectionRayDepth"},
        {&work.radiance, traced, PixelFormat::RGBA16Float, "RadiaReflectionRadiance"},
        {&out.hits, traced, PixelFormat::R32Uint, "RadiaReflectionHits"},
        {&work.resolved, view, PixelFormat::RGBA16Float, "RadiaReflectionResolved"},
        {&out.accumulated, view, PixelFormat::RGBA16Float, "RadiaReflectionAccumulated"},
        {&out.frames, view, PixelFormat::R16Float, "RadiaReflectionFrames"},
        {&out.layer, inputs.bufferSize, PixelFormat::RGBA16Float, "RadiaReflectionLayer"}};
    for (const TextureRequest& request : textures) {
        auto made =
            post_pass::CreateTexture(graph, request.size, 1, request.format, request.name, false);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        *request.target = made.Value();
    }

    const uint64 rayUints =
        uint64{out.layout.RayCount()} * (RadiaProbeRemainingBytes / sizeof(uint32));
    constexpr uint64 ArgumentUints = RadiaLightingArgumentsBytes / sizeof(uint32);
    const BufferRequest buffers[] = {
        {&work.tiles, out.layout.TileCount(), "RadiaReflectionTiles", false},
        {&work.tileCounts, 1, "RadiaReflectionTileCounts", false},
        {&work.tileArguments, ArgumentUints, "RadiaReflectionTileArguments", true},
        {&work.remainingCounts, 1, "RadiaReflectionRemainingCounts", false},
        {&work.remainingRays, rayUints, "RadiaReflectionRemainingRays", false},
        {&work.remainingArguments, ArgumentUints, "RadiaReflectionRemainingArguments", true}};
    for (const BufferRequest& request : buffers) {
        auto made =
            radia_lighting::CreateRawBuffer(graph, request.uints, request.name, request.indirect);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        *request.target = made.Value();
    }

    return Result<void>::Success();
}

// CS들의 자원이다. CS마다 자원 지도가 자기가 쓰는 것만 고른다. 셋은 깊이와 법선만 다르다. 불투명한
// 장면의 반사면 모두 같다.
struct RadiaReflectionParameterSets {
    // 반사를 받는 표면을 읽는다(타일 고르기, 광선, 잡음 지우기).
    const RadiaProbeParameters* surface = nullptr;
    // 받는 표면의 법선과, 광선이 지나는 장면의 깊이를 읽는다(화면 추적).
    const RadiaProbeParameters* screen = nullptr;
    // 광선이 지나는 장면만 읽는다(거리장 추적과 광선 추적).
    const RadiaProbeParameters* field = nullptr;
};

Result<RadiaReflectionParameterSets>
MakeRadiaReflectionParameters(RenderGraph& graph, const RadiaReflectionInputs& inputs,
                              const RadiaReflectionWork& work) noexcept {
    using Out = Result<RadiaReflectionParameterSets>;
    auto* parameters = graph.AllocateParameters<RadiaProbeParameters>();
    auto missing = post_pass::AddEmptyTexture(graph, 1, graphics::PixelFormat::RGBA16Float,
                                              "RadiaReflectionMissingInput");
    // 반사 광선은 world probe를 읽지 않는다(37.5o절 RDD130).
    auto worldProbes = radia_trace::MakeEmptyWorldProbes(graph);
    if (parameters == nullptr || !missing || !worldProbes) {
        return Out::Failure(parameters == nullptr ? ErrorCode::OutOfMemory
                            : !missing            ? missing.Error()
                                                  : worldProbes.Error());
    }

    const RadiaReflectionTargets& targets = work.targets;
    const bool previous = HasPreviousReflection(inputs);
    radia_lighting::GraphViews views(graph);
    radia_trace::FillInputs(*inputs.trace, worldProbes.Value(), missing.Value(), views,
                            *parameters);
    parameters->radiaReflectionTiles.view = views.Read(work.tiles);
    parameters->radiaReflectionTileCounts.view = views.Read(work.tileCounts);
    parameters->radiaReflectionRays.view = views.Read(work.rays);
    parameters->radiaReflectionRayDepth.view = views.Read(targets.rayDepth);
    parameters->radiaProbeRadiance.view = views.Read(work.radiance);
    parameters->radiaProbeHits.view = views.Read(targets.hits);
    parameters->radiaRemainingCounts.view = views.Read(work.remainingCounts);
    parameters->radiaRemainingRays.view = views.Read(work.remainingRays);
    parameters->radiaReflectionResolved.view = views.Read(work.resolved);
    parameters->radiaReflectionAccumulated.view = views.Read(targets.accumulated);
    parameters->radiaReflectionFrames.view = views.Read(targets.frames);
    parameters->radiaPreviousReflection.view =
        views.Read(previous ? inputs.previousReflection : missing.Value());
    parameters->radiaPreviousReflectionFrames.view =
        views.Read(previous ? inputs.previousFrames : missing.Value());

    parameters->radiaReflectionTilesTarget.view = views.Write(work.tiles);
    parameters->radiaReflectionTileCountsTarget.view = views.Write(work.tileCounts);
    parameters->radiaReflectionRaysTarget.view = views.Write(work.rays);
    parameters->radiaReflectionRayDepthTarget.view = views.Write(targets.rayDepth);
    parameters->radiaProbeRadianceTarget.view = views.Write(work.radiance);
    parameters->radiaProbeHitsTarget.view = views.Write(targets.hits);
    parameters->radiaRemainingCountsTarget.view = views.Write(work.remainingCounts);
    parameters->radiaRemainingRaysTarget.view = views.Write(work.remainingRays);
    parameters->radiaReflectionResolvedTarget.view = views.Write(work.resolved);
    parameters->radiaReflectionAccumulatedTarget.view = views.Write(targets.accumulated);
    parameters->radiaReflectionFramesTarget.view = views.Write(targets.frames);
    parameters->radiaReflectionLayerTarget.view = views.Write(targets.layer);

    RadiaReflectionParameterSets sets{parameters, parameters, parameters};
    if (!inputs.surface.IsNull()) {
        auto* screen = graph.AllocateParameters<RadiaProbeParameters>();
        auto* surface = graph.AllocateParameters<RadiaProbeParameters>();
        if (screen == nullptr || surface == nullptr) {
            return Out::Failure(ErrorCode::OutOfMemory);
        }

        *screen = *parameters;
        screen->gbufferA.view = views.Read(inputs.surface.gbufferA);
        *surface = *screen;
        surface->sceneDepth.texture = inputs.surface.depth;
        surface->gbufferB.view = views.Read(inputs.surface.gbufferB);
        surface->gbufferD.view = views.ReadArray(missing.Value());
        surface->radiaPreviousSceneDepth.view =
            views.Read(previous ? inputs.previousDepth : missing.Value());
        sets.screen = screen;
        sets.surface = surface;
    }

    auto made = views.Status();
    return made ? Out::Success(sets) : Out::Failure(made.Error());
}

// 추적하는 CS의 상수다(Radia/RadiaReflectionCommon.rsh).
RadiaProbeConstants MakeReflectionTraceConstants(const RadiaReflectionInputs& inputs,
                                                 const RadiaReflectionLayout& layout) noexcept {
    const RadiaProbeInputs& trace = *inputs.trace;
    const RadiaReflectionSettings& settings = trace.settings.reflection;
    const bool screenTraces = settings.screenTraces && trace.quality.reflectionScreenTraces;
    uint32 flags = radia_trace::FlagsOf(trace);
    flags |= settings.sceneColorAtHit ? RadiaReflectionFlagHitColor : 0u;
    flags |= screenTraces && settings.distantScreenTraces ? RadiaReflectionFlagDistant : 0u;
    RadiaProbeConstants constants = radia_trace::MakeConstants(trace);
    constants.probeGrid =
        shader::ShaderUint4{static_cast<uint32>(layout.traceSize.x),
                            static_cast<uint32>(layout.traceSize.y), layout.factor, 0u};
    constants.probeTrace =
        shader::ShaderUint4{0u, static_cast<uint32>(math::Max(settings.distantMaxDistance, 0.0f)),
                            0u, static_cast<uint32>(trace.frameNumber % RadiaReflectionSequence)};
    constants.probeControl = shader::ShaderUint4{
        0u, flags, screenTraces ? settings.screenIterations : 0u, trace.surface.size};
    constants.probeScreen =
        shader::ShaderFloat4{settings.screenThickness, settings.historyDepthThickness,
                             RadiaMaxTraceDistanceOf(trace.settings, trace.quality), 0.0f};
    constants.probeField.w = settings.maxRayIntensity;
    if (!settings.feedback) {
        // 타일의 크기가 0이면 적지 않는다.
        constants.probeFeedback.x = 0u;
    }

    return constants;
}

// 나머지 CS의 상수다. 함께 쓰는 칸은 추적하는 쪽에서 받는다.
RadiaProbeConstants MakeReflectionScreenConstants(const RadiaReflectionInputs& inputs,
                                                  const RadiaReflectionLayout& layout,
                                                  const RadiaProbeConstants& traced) noexcept {
    const RadiaReflectionSettings& settings = inputs.trace->settings.reflection;
    RadiaProbeConstants constants = traced;
    float maxRoughness = layout.maxRoughness;
    if (!inputs.surface.IsNull()) {
        // 표면에 custom data와 속도가 없다.
        constants.probeControl.y &= ~(RadiaProbeFlagVelocity | RadiaProbeFlagCustomData |
                                      RadiaProbeFlagClearCoatBottomNormal);
        maxRoughness = RadiaReflectionAnyRoughness;
    }

    constants.probeControl.y |= HasPreviousReflection(inputs) ? RadiaReflectionFlagHistory : 0u;
    constants.probeScale =
        shader::ShaderFloat4{maxRoughness, settings.foliageMaxRoughness,
                             1.0f / math::Max(settings.roughnessFade, RadiaReflectionMinFade),
                             math::Clamp(settings.samplingBias, 0.0f, 1.0f)};
    constants.probePreviousColor =
        shader::ShaderFloat4{layout.gatherRadius, static_cast<float>(layout.gatherSamples),
                             layout.filterRadius, static_cast<float>(layout.filterSamples)};
    constants.probeScreen = shader::ShaderFloat4{
        static_cast<float>(math::Max(settings.temporalMaxFrames, 1u)), settings.temporalClampScale,
        settings.temporalDistanceThreshold, inputs.previousScale};
    return constants;
}

// 히트에서 다시 튕기는 규칙이다. 화면의 반사와 같은 값을 쓴다.
radia_trace::HitPathSettings RadiaReflectionPaths(const RadiaReflectionSettings& settings,
                                                  const RadiaReflectionLayout& layout) noexcept {
    radia_trace::HitPathSettings paths;
    paths.bounces = layout.bounces;
    paths.maxRoughness = layout.maxRoughness;
    paths.roughnessFade = math::Max(settings.roughnessFade, RadiaReflectionMinFade);
    paths.samplingBias = math::Clamp(settings.samplingBias, 0.0f, 1.0f);
    return paths;
}

Result<void> AddRadiaReflectionDispatches(const SceneGpuFrame& frame,
                                          const RadiaReflectionShaders& shaders,
                                          const RadiaLightingShaders& lighting,
                                          const RadiaReflectionInputs& inputs,
                                          const RadiaReflectionWork& work) noexcept {
    auto parameters = MakeRadiaReflectionParameters(frame.graph, inputs, work);
    if (!parameters) {
        return Result<void>::Failure(parameters.Error());
    }

    radia_lighting::GraphViews views(frame.graph);
    const GraphBufferView zeros[] = {views.Write(work.tileCounts),
                                     views.Write(work.remainingCounts)};
    if (auto made = views.Status(); !made) {
        return made;
    }

    if (auto cleared = engine_compute::AddRawClear(
            frame.graph, zeros, 0u, RadiaReflectionClearPassName, "The Radia reflection lists");
        !cleared) {
        return cleared;
    }

    const RadiaReflectionLayout& layout = work.targets.layout;
    const RadiaProbeConstants traceConstants = MakeReflectionTraceConstants(inputs, layout);
    const RadiaProbeConstants screenConstants =
        MakeReflectionScreenConstants(inputs, layout, traceConstants);
    const graphics::PipelineBindingNames screenNames = RadiaReflectionScreenNames();
    const graphics::PipelineBindingNames traceNames =
        radia_trace::TraceNames(RadiaReflectionReadNames());
    const graphics::PipelineBindingNames fieldNames =
        radia_trace::TraceNames(radia_trace::FieldNames());
    const SharedConstantBindings& bindings = *inputs.trace->bindings;
    const RadiaReflectionParameterSets& sets = parameters.Value();
    RadiaReflectionRecorder screen(frame, sets.surface, screenConstants, bindings);
    RadiaReflectionRecorder trace(frame, sets.screen, traceConstants, bindings);
    screen.Add(shaders.tiles, screenNames, RadiaReflectionTilesPassName,
               ComputeGroupCount{static_cast<uint32>(layout.tiles.x),
                                 static_cast<uint32>(layout.tiles.y), 1});
    if (auto added = screen.Status(); !added) {
        return added;
    }

    radia_lighting::ArgumentsRequest tileRequest;
    tileRequest.counts = work.tileCounts;
    tileRequest.target = work.tileArguments;
    tileRequest.count = 1;
    if (auto added = radia_lighting::AddArgumentsPass(frame, lighting, tileRequest); !added) {
        return added;
    }

    // 고른 타일마다 묶음 하나다.
    const engine_compute::IndirectGroups eachTile{work.tileArguments,
                                                  RadiaLightingArgumentsPerElement};
    screen.Add(shaders.rays, screenNames, RadiaReflectionRaysPassName, ComputeGroupCount{},
               eachTile);
    if (auto added = screen.Status(); !added) {
        return added;
    }

    trace.Add(shaders.screenTrace, traceNames, RadiaReflectionScreenTracePassName,
              ComputeGroupCount{}, eachTile);
    trace.Add(shaders.compact, traceNames, RadiaReflectionCompactPassName, ComputeGroupCount{},
              eachTile);
    if (auto added = trace.Status(); !added) {
        return added;
    }

    radia_lighting::ArgumentsRequest rayRequest;
    rayRequest.counts = work.remainingCounts;
    rayRequest.target = work.remainingArguments;
    rayRequest.count = 1;
    if (auto added = radia_lighting::AddArgumentsPass(frame, lighting, rayRequest); !added) {
        return added;
    }

    const RadiaProbeInputs& traceInputs = *inputs.trace;
    if (ReflectionsTraceRays(traceInputs, shaders)) {
        const radia_trace::RayTraceRequest request{
            shaders.rayTrace,
            RadiaReflectionRayTracePassName,
            RadiaReflectionRayRecordPassName,
            RadiaReflectionRayResolvePassName,
            work.remainingArguments,
            layout.RayCount(),
            ReflectionsShadeHits(
                RadiaRayLightingOf(traceInputs.settings.rayTracing, traceInputs.quality)),
            RadiaReflectionPaths(traceInputs.settings.reflection, layout)};
        auto added = radia_trace::AddRayTracePasses(frame, traceInputs, *sets.field, traceConstants,
                                                    request);
        if (!added) {
            return added;
        }
    } else {
        trace.SetParameters(sets.field);
        trace.Add(shaders.fieldTrace, fieldNames, RadiaReflectionFieldTracePassName,
                  ComputeGroupCount{}, engine_compute::IndirectGroups{work.remainingArguments, 0});
        if (auto added = trace.Status(); !added) {
            return added;
        }
    }

    screen.Add(shaders.resolve, screenNames, RadiaReflectionResolvePassName, ComputeGroupCount{},
               eachTile);
    screen.Add(shaders.temporal, screenNames, RadiaReflectionTemporalPassName, ComputeGroupCount{},
               eachTile);
    screen.Add(shaders.spatial, screenNames, RadiaReflectionSpatialPassName, ComputeGroupCount{},
               eachTile);
    return screen.Status();
}

} // namespace

Result<void> OpenRadiaReflections(Allocator& allocator, ShaderSet& shaders,
                                  const SharedConstantSlotTable& slots,
                                  RadiaReflectionShaders& out) noexcept {
    struct Request {
        const shader::ShaderTypeName& type;
        graphics::PipelineBindingNames names;
        RadiaProbeShaderPass* target;
    };

    RadiaReflectionShaders opened;
    const graphics::PipelineBindingNames screen = RadiaReflectionScreenNames();
    const graphics::PipelineBindingNames trace =
        radia_trace::TraceNames(RadiaReflectionReadNames());
    const graphics::PipelineBindingNames field = radia_trace::TraceNames(radia_trace::FieldNames());
    const Request requests[] = {
        {RadiaReflectionTilesComputeType, screen, &opened.tiles},
        {RadiaReflectionRaysComputeType, screen, &opened.rays},
        {RadiaReflectionScreenTraceComputeType, trace, &opened.screenTrace},
        {RadiaReflectionCompactComputeType, trace, &opened.compact},
        {RadiaReflectionFieldTraceComputeType, field, &opened.fieldTrace},
        {RadiaReflectionResolveComputeType, screen, &opened.resolve},
        {RadiaReflectionTemporalComputeType, screen, &opened.temporal},
        {RadiaReflectionSpatialComputeType, screen, &opened.spatial},
        {RadiaSceneDepthComputeType, RadiaSceneDepthNames(), &opened.sceneDepth}};
    for (const Request& request : requests) {
        auto made = radia_probe::OpenPass<RadiaProbeParameters>(
            allocator, shaders, slots, request.type, 0, request.names, *request.target);
        if (!made) {
            return made;
        }
    }

    if (auto rays = radia_trace::OpenRayTracePasses<RadiaProbeParameters>(
            allocator, shaders, slots, RadiaReflectionRayTraceComputeType, radia_trace::RayNames(),
            opened.rayTrace);
        !rays) {
        return rays;
    }

    out = Move(opened);
    return Result<void>::Success();
}

Result<RadiaReflectionTargets>
AddRadiaReflectionPasses(const SceneGpuFrame& frame, const RadiaReflectionShaders& shaders,
                         const RadiaLightingShaders& lighting,
                         const RadiaReflectionInputs& inputs) noexcept {
    using Out = Result<RadiaReflectionTargets>;
    if (!shaders.IsOpen() || !lighting.IsOpen() || !HasRadiaReflectionInputs(inputs, shaders)) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    RadiaReflectionWork work;
    work.targets.layout = MakeRadiaReflectionLayout(
        inputs.trace->settings.reflection, inputs.trace->quality, inputs.trace->renderSize);
    if (auto made = CreateRadiaReflectionResources(frame.graph, inputs, work); !made) {
        return Out::Failure(made.Error());
    }

    auto added = AddRadiaReflectionDispatches(frame, shaders, lighting, inputs, work);
    return added ? Out::Success(work.targets) : Out::Failure(added.Error());
}

Result<GraphTexture> AddRadiaSceneDepthPass(const SceneGpuFrame& frame,
                                            const RadiaReflectionShaders& shaders,
                                            const RadiaProbeInputs& inputs) noexcept {
    using Out = Result<GraphTexture>;
    if (!shaders.IsOpen() || inputs.bindings == nullptr || inputs.sceneDepth.IsNull() ||
        inputs.renderSize.x <= 0 || inputs.renderSize.y <= 0) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    auto target =
        post_pass::CreateTexture(frame.graph, inputs.renderSize, 1, graphics::PixelFormat::R32Float,
                                 "RadiaSceneDepth", false);
    auto* const parameters = frame.graph.AllocateParameters<RadiaProbeParameters>();
    if (!target || parameters == nullptr) {
        return Out::Failure(!target ? target.Error() : ErrorCode::OutOfMemory);
    }

    radia_lighting::GraphViews views(frame.graph);
    parameters->sceneDepth.texture = inputs.sceneDepth;
    parameters->sceneDepth.sampler = radia_lighting::TexelSampler();
    parameters->radiaSceneDepthTarget.view = views.Write(target.Value());
    if (auto made = views.Status(); !made) {
        return Out::Failure(made.Error());
    }

    const RadiaProbeConstants constants{};
    RadiaReflectionRecorder recorder(frame, parameters, constants, *inputs.bindings);
    recorder.Add(shaders.sceneDepth, RadiaSceneDepthNames(), RadiaSceneDepthPassName,
                 ComputeGroupCount{
                     GroupsFor(static_cast<uint32>(inputs.renderSize.x), RadiaSceneDepthGroup),
                     GroupsFor(static_cast<uint32>(inputs.renderSize.y), RadiaSceneDepthGroup), 1});
    auto added = recorder.Status();
    return added ? Out::Success(target.Value()) : Out::Failure(added.Error());
}

} // namespace rocks::render
