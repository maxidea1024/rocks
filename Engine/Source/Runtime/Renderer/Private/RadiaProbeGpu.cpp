#include <Renderer/RadiaProbeGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <RenderBase/ComputeDispatch.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/RendererLog.h>
#include <Renderer/SceneGpuFrame.h>
#include <Renderer/SkyLightGpu.h>
#include <RendererShaders/RadiaProbeShaderParameters.h>
#include <RendererShaders/RadiaProbeShaderParameters.shaderparams.h>
#include <RendererShaders/RadiaShaderTypes.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <Shared/RadiaLightingLayout.h>
#include <Shared/RadiaProbeLayout.h>

#include "DistanceFieldBindings.h"
#include "EngineComputeDispatch.h"
#include "PostPassHelpers.h"
#include "RadiaLightingPasses.h"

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

// thread 하나가 probe나 광선 하나인 CS와, 타일 하나인 CS의 묶음 크기다.
constexpr uint32 RadiaProbeLinearGroup = 64;
constexpr uint32 RadiaProbeTileGroup = 8;
// 광선의 시작을 표면에서 띄우는 거리(cm)다(UE r.Lumen.DiffuseIndirect.SurfaceBias).
constexpr float RadiaProbeSurfaceBias = 5.0f;
// 카메라에서 이 거리(cm)부터 객체마다의 거리장을 쓰지 않는다(UE
// r.Lumen.DiffuseIndirect.CardTraceEndDistanceFromCamera).
constexpr float RadiaProbeMeshTraceEnd = 4000.0f;
// 이보다(cm) 멀리서 맞은 광선에는 하늘을 다 더한다(UE LumenFullSkylightLeakingDistance).
constexpr float RadiaProbeFullLeakDistance = 1000.0f;

// 쓰는 자원의 이름은 CS마다 여덟까지라 놓는 쪽과 추적하는 쪽으로 나눈다.
graphics::PipelineBindingNames RadiaProbeReadNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = RadiaProbeCountsName;
    names.bufferViews[1] = RadiaProbePixelsName;
    names.bufferViews[2] = RadiaRemainingCountsName;
    names.bufferViews[3] = RadiaRemainingRaysName;
    names.bufferViews[4] = DistanceFieldObjectsName;
    names.bufferViews[5] = DistanceFieldAssetsName;
    names.bufferViews[6] = DistanceFieldIndirectionName;
    names.bufferViews[7] = DistanceFieldObjectRowsName;
    names.bufferViews[8] = GlobalDistanceFieldClipmapsName;
    names.bufferViews[9] = GlobalDistanceFieldPageTableName;
    names.bufferViews[10] = GlobalDistanceFieldPageObjectsName;
    names.bufferViews[11] = RadiaCardsName;
    names.bufferViews[12] = RadiaMeshCardsName;
    names.bufferViews[13] = RadiaPagesName;
    names.bufferViews[14] = RadiaCardPagesName;
    names.bufferViews[15] = RadiaInstancesName;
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

graphics::PipelineBindingNames RadiaProbeTraceNames() noexcept {
    graphics::PipelineBindingNames names = RadiaProbeReadNames();
    names.writableTextures[0] = RadiaProbeRadianceTargetName;
    names.writableTextures[1] = RadiaProbeHitsTargetName;
    names.writableBuffers[2] = RadiaRemainingCountsTargetName;
    names.writableBuffers[3] = RadiaRemainingRaysTargetName;
    names.writableTextures[4] = RadiaFeedbackTargetName;
    return names;
}

// 결과와, 추적하는 동안만 쓰는 버퍼다.
struct RadiaProbeWork {
    RadiaProbeTargets targets;
    GraphBuffer remainingCounts;
    GraphBuffer remainingRays;
    GraphBuffer remainingArguments;
};

bool HasRadiaProbeInputs(const RadiaProbeInputs& inputs) noexcept {
    return !inputs.layout.IsEmpty() && inputs.layout.maxProbes >= inputs.layout.TileCount() &&
           !inputs.globalField.pageObjects.IsNull() && !inputs.meshFields.objects.IsNull() &&
           !inputs.meshFields.gpuRowObjects.IsNull() && !inputs.scene.cards.IsNull() &&
           !inputs.surface.depth.IsNull() && inputs.surface.size != 0 &&
           !inputs.lighting.final.IsNull() && !inputs.feedback.board.IsNull() &&
           inputs.bindings != nullptr && !inputs.skyCube.IsNull() && !inputs.blueNoise.IsNull() &&
           !inputs.sceneDepth.IsNull() && !inputs.closestHzb.IsNull() &&
           inputs.gbufferA.IsNull() == inputs.gbufferB.IsNull();
}

bool HasPreviousProbes(const RadiaProbeHistory& previous) noexcept {
    return !previous.probePosition.IsNull() && !previous.probeRadiance.IsNull();
}

bool HasPreviousScene(const RadiaProbeHistory& previous) noexcept {
    return !previous.sceneColor.IsNull() && !previous.sceneDepth.IsNull();
}

Result<void> CreateRadiaProbeTextures(RenderGraph& graph, const RadiaProbeLayout& layout,
                                      RadiaProbeTargets& out) noexcept {
    struct Request {
        GraphTexture* target;
        IntVec2 size;
        graphics::PixelFormat format;
        const char* name;
    };

    const IntVec2 probes = layout.ProbeAtlasSize();
    const IntVec2 rays = layout.RayAtlasSize();
    const Request requests[] = {
        {&out.position, probes, graphics::PixelFormat::RGBA32Float, "RadiaProbePosition"},
        {&out.normal, probes, graphics::PixelFormat::RGBA8Unorm, "RadiaProbeNormal"},
        {&out.rayInfo, rays, graphics::PixelFormat::R32Uint, "RadiaProbeRayInfo"},
        {&out.radiance, rays, graphics::PixelFormat::RGBA16Float, "RadiaProbeTraceRadiance"},
        {&out.hits, rays, graphics::PixelFormat::R32Uint, "RadiaProbeHits"}};
    for (const Request& request : requests) {
        auto made =
            post_pass::CreateTexture(graph, request.size, 1, request.format, request.name, false);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        *request.target = made.Value();
    }

    return Result<void>::Success();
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
Result<const RadiaProbeParameters*> MakeRadiaProbeParameters(RenderGraph& graph,
                                                             const RadiaProbeInputs& inputs,
                                                             const RadiaProbeWork& work) noexcept {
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
    const auto linearClamp = post_pass::BilinearSampler(graphics::AddressMode::Clamp);
    radia_lighting::GraphViews views(graph);
    parameters->sceneDepth.texture = inputs.sceneDepth;
    parameters->sceneDepth.sampler = radia_lighting::TexelSampler();
    parameters->gbufferA.view = views.Read(orFallback(inputs.gbufferA));
    parameters->gbufferB.view = views.Read(orFallback(inputs.gbufferB));
    parameters->sceneVelocity.view = views.Read(orFallback(inputs.velocity));
    parameters->radiaClosestHzb.view = views.Read(inputs.closestHzb);
    parameters->radiaProbeNoise.view = views.Read(inputs.blueNoise);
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
    parameters->radiaPreviousSceneColor.texture = orFallback(inputs.previous.sceneColor);
    parameters->radiaPreviousSceneColor.sampler = linearClamp;
    parameters->radiaPreviousSceneDepth.view = views.Read(orFallback(inputs.previous.sceneDepth));

    FillDistanceFieldBinding(inputs.meshFields, *parameters);
    parameters->distanceFieldObjectRows.view = inputs.meshFields.gpuRowObjects;
    FillGlobalDistanceFieldBinding(inputs.globalField, *parameters);
    parameters->globalDistanceFieldPageObjects.view = inputs.globalField.pageObjects;
    parameters->radiaCards.view = inputs.scene.cards;
    parameters->radiaMeshCards.view = inputs.scene.meshCards;
    parameters->radiaPages.view = inputs.scene.pages;
    parameters->radiaCardPages.view = inputs.scene.cardPages;
    parameters->radiaInstances.view = inputs.scene.instances;
    parameters->radiaSurfaceDepth.texture = inputs.surface.depth;
    parameters->radiaSurfaceDepth.sampler = radia_lighting::TexelSampler();
    parameters->radiaSurfaceValues.texture = inputs.lighting.final;
    parameters->radiaSurfaceValues.sampler = radia_lighting::TexelSampler();
    parameters->radiaSkyCube.texture = inputs.skyCube;
    parameters->radiaSkyCube.sampler = SamplerOverride::Of(SkyLightCubeSampler());

    parameters->radiaProbePositionTarget.view = views.Write(targets.position);
    parameters->radiaProbeNormalTarget.view = views.Write(targets.normal);
    parameters->radiaProbeCountsTarget.view = views.Write(targets.counts);
    parameters->radiaProbePixelsTarget.view = views.Write(targets.pixels);
    parameters->radiaProbeHeadersTarget.view = views.Write(targets.headers);
    parameters->radiaProbeArgumentsTarget.view = views.Write(targets.arguments);
    parameters->radiaProbeRayInfoTarget.view = views.Write(targets.rayInfo);
    parameters->radiaProbeRadianceTarget.view = views.Write(targets.radiance);
    parameters->radiaProbeHitsTarget.view = views.Write(targets.hits);
    parameters->radiaRemainingCountsTarget.view = views.Write(work.remainingCounts);
    parameters->radiaRemainingRaysTarget.view = views.Write(work.remainingRays);
    parameters->radiaFeedbackTarget.view = views.Write(inputs.feedback.board);
    auto made = views.Status();
    return made ? Out::Success(parameters) : Out::Failure(made.Error());
}

uint32 RadiaProbeFlagsOf(const RadiaProbeInputs& inputs) noexcept {
    uint32 flags = 0;
    flags |= !inputs.gbufferA.IsNull() ? RadiaProbeFlagGBuffer : 0u;
    flags |= inputs.settings.probe.importanceSampling ? RadiaProbeFlagImportance : 0u;
    flags |= HasPreviousProbes(inputs.previous) ? RadiaProbeFlagPreviousProbes : 0u;
    flags |= HasPreviousScene(inputs.previous) ? RadiaProbeFlagPreviousScene : 0u;
    flags |= !inputs.velocity.IsNull() ? RadiaProbeFlagVelocity : 0u;
    return flags;
}

RadiaProbeConstants MakeRadiaProbeConstants(const RadiaProbeInputs& inputs) noexcept {
    const RadiaProbeSettings& probe = inputs.settings.probe;
    const RadiaProbeLayout& layout = inputs.layout;
    const uint32 sequence = RadiaProbeSequenceOf(probe, inputs.frameNumber);
    const IntVec2 jitter = layout.JitterOf(sequence);
    RadiaProbeConstants constants{};
    constants.probeGrid = shader::ShaderUint4{layout.width, layout.height,
                                              layout.height + layout.extraRows, layout.tileSize};
    constants.probeTrace = shader::ShaderUint4{layout.rays, static_cast<uint32>(jitter.x),
                                               static_cast<uint32>(jitter.y), sequence};
    constants.probeControl =
        shader::ShaderUint4{layout.maxProbes, RadiaProbeFlagsOf(inputs),
                            probe.screenTraces ? probe.screenIterations : 0u, inputs.surface.size};
    constants.probeScreen = shader::ShaderFloat4{probe.screenThickness, probe.historyDepthThickness,
                                                 inputs.maxTraceDistance, probe.minTracePdf};
    constants.probePreviousColor = shader::ShaderFloat4{
        inputs.previous.sceneColorUvScale.x, inputs.previous.sceneColorUvScale.y,
        inputs.previous.sceneColorUvBias.x, inputs.previous.sceneColorUvBias.y};
    constants.probeField = shader::ShaderFloat4{RadiaProbeSurfaceBias, probe.meshTraceDistance,
                                                1.0f / RadiaCachedPreExposureOf(inputs.settings),
                                                inputs.skylightLeaking};
    constants.probeFeedback = shader::ShaderUint4{
        inputs.feedback.tileSize, static_cast<uint32>(inputs.feedback.jitter.x),
        static_cast<uint32>(inputs.feedback.jitter.y), inputs.feedback.firstRow};
    constants.probeScale = shader::ShaderFloat4{
        inputs.settings.feedback.levelBias, inputs.previous.sceneColorScale,
        RadiaProbeFullLeakDistance, math::Max(RadiaProbeMeshTraceEnd, probe.meshTraceDistance)};
    return constants;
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

// 같은 자원과 상수로 CS들을 잇달아 부른다. 처음 난 오류에서 멈춘다.
class RadiaProbeRecorder {
public:
    RadiaProbeRecorder(const SceneGpuFrame& frame, const RadiaProbeParameters* parameters,
                       const RadiaProbeConstants& constants,
                       const SharedConstantBindings& bindings) noexcept
        : frame_(frame), parameters_(parameters), constants_(constants), bindings_(bindings) {
    }

    void Add(const RadiaProbeShaderPass& pass, const graphics::PipelineBindingNames& names,
             TraceScopeName& name, ComputeGroupCount groups,
             const engine_compute::IndirectGroups& indirect = {}) noexcept {
        if (!status_) {
            return;
        }

        auto added = engine_compute::AddSharedDispatch(
            frame_.graph, frame_.cache, frame_.shaders, pass.shader.entry, *pass.shader.map, names,
            parameters_, constants_, bindings_, pass.slots, groups, name, indirect);
        if (!added) {
            status_ = false;
            error_ = added.Error();
        }
    }

    Result<void> Status() const noexcept {
        return status_ ? Result<void>::Success() : Result<void>::Failure(error_);
    }

private:
    const SceneGpuFrame& frame_;
    const RadiaProbeParameters* parameters_;
    const RadiaProbeConstants& constants_;
    const SharedConstantBindings& bindings_;
    bool status_ = true;
    ErrorCode error_ = ErrorCode::None;
};

Result<void> AddRadiaProbeDispatches(const SceneGpuFrame& frame, const RadiaProbeShaders& shaders,
                                     const RadiaLightingShaders& lighting,
                                     const RadiaProbeInputs& inputs,
                                     const RadiaProbeWork& work) noexcept {
    auto parameters = MakeRadiaProbeParameters(frame.graph, inputs, work);
    if (!parameters) {
        return Result<void>::Failure(parameters.Error());
    }

    const RadiaProbeLayout& layout = inputs.layout;
    const RadiaProbeConstants constants = MakeRadiaProbeConstants(inputs);
    const graphics::PipelineBindingNames placeNames = RadiaProbePlaceNames();
    const graphics::PipelineBindingNames traceNames = RadiaProbeTraceNames();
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

    recorder.Add(shaders.fieldTrace, traceNames, RadiaProbeFieldTracePassName, ComputeGroupCount{},
                 engine_compute::IndirectGroups{work.remainingArguments, 0});
    return recorder.Status();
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
    const graphics::PipelineBindingNames trace = RadiaProbeTraceNames();
    const Request requests[] = {{RadiaProbePlaceComputeType, 0, place, &opened.place},
                                {RadiaProbePlaceComputeType, 1, place, &opened.placeExtra},
                                {RadiaProbeAdaptiveComputeType, 0, place, &opened.adaptive},
                                {RadiaProbeArgumentsComputeType, 0, place, &opened.arguments},
                                {RadiaProbeRaysComputeType, 0, place, &opened.rays},
                                {RadiaProbeScreenTraceComputeType, 0, trace, &opened.screenTrace},
                                {RadiaProbeCompactComputeType, 0, trace, &opened.compact},
                                {RadiaProbeFieldTraceComputeType, 0, trace, &opened.fieldTrace}};
    for (const Request& request : requests) {
        auto made = post_pass::OpenPass(allocator, shaders, request.type, request.permutation,
                                        shader::ShaderParameterLayoutOf<RadiaProbeParameters>(),
                                        request.names);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        const char* reason = nullptr;
        const shader::ShaderBindingLayout* stages[] = {shaders.BindingLayout(made.Value().entry)};
        auto slotMap = SharedConstantSlotMap::Build(slots, stages, &reason);
        if (!slotMap) {
            Log::Error(LogRenderer, "Renderer {Type} shared constant map failed: {Reason}",
                       request.type.name, reason != nullptr ? reason : "no reason");
            return Result<void>::Failure(slotMap.Error());
        }

        request.target->shader = Move(made.Value());
        request.target->slots = slotMap.Value();
    }

    out = Move(opened);
    return Result<void>::Success();
}

Result<RadiaProbeTargets> AddRadiaProbeTracePasses(const SceneGpuFrame& frame,
                                                   const RadiaProbeShaders& shaders,
                                                   const RadiaLightingShaders& lighting,
                                                   const RadiaProbeInputs& inputs) noexcept {
    using Out = Result<RadiaProbeTargets>;
    if (!shaders.IsOpen() || !lighting.IsOpen() || !HasRadiaProbeInputs(inputs)) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    RadiaProbeWork work;
    work.targets.layout = inputs.layout;
    if (auto made = CreateRadiaProbeTextures(frame.graph, inputs.layout, work.targets); !made) {
        return Out::Failure(made.Error());
    }

    if (auto made = CreateRadiaProbeBuffers(frame.graph, inputs.layout, work); !made) {
        return Out::Failure(made.Error());
    }

    if (auto cleared = AddRadiaProbeClears(frame.graph, inputs, work); !cleared) {
        return Out::Failure(cleared.Error());
    }

    auto added = AddRadiaProbeDispatches(frame, shaders, lighting, inputs, work);
    return added ? Out::Success(work.targets) : Out::Failure(added.Error());
}

} // namespace rocks::render
