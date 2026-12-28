#include <Renderer/RadiaTranslucencyGpu.h>

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/InstanceCullingGpu.h>
#include <Renderer/RadiaSceneQuality.h>
#include <Renderer/RadiaWorldProbeGpu.h>
#include <Renderer/SceneGpuFrame.h>
#include <Renderer/SkyLightGpu.h>
#include <RendererShaders/RadiaShaderTypes.h>
#include <RendererShaders/RadiaTranslucencyShaderParameters.h>
#include <RendererShaders/RadiaTranslucencyShaderParameters.shaderparams.h>
#include <RendererShaders/RaySceneShaderTypes.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <Shared/RadiaTranslucencyLayout.h>

#include "DistanceFieldBindings.h"
#include "PostPassHelpers.h"
#include "RadiaLightingPasses.h"
#include "RadiaProbePasses.h"
#include "RadiaRayBindings.h"
#include "RadiaTraceBindings.h"

namespace rocks::render {

namespace {

TraceScopeName RadiaTranslucencyMarkPassName("Renderer.RadiaTranslucencyMark");
TraceScopeName RadiaTranslucencyTracePassName("Renderer.RadiaTranslucencyTrace");
TraceScopeName RadiaTranslucencyRayTracePassName("Renderer.RadiaTranslucencyRayTrace");
TraceScopeName RadiaTranslucencyFilterPassName("Renderer.RadiaTranslucencyFilter");
TraceScopeName RadiaTranslucencyTemporalPassName("Renderer.RadiaTranslucencyTemporal");
TraceScopeName RadiaTranslucencyPackPassName("Renderer.RadiaTranslucencyPack");

constexpr char RadiaTranslucencyVolumeLabel[] = "RadiaTranslucencyVolume";
// CS의 묶음 한 변의 texel 수다.
constexpr uint32 RadiaTranslucencyGroup = 8;
constexpr uint32 RadiaTranslucencyAxes = 3;
constexpr float RadiaTranslucencyMinDeviation = 0.01f;

using RadiaTranslucencyRecorder =
    radia_probe::Recorder<RadiaTranslucencyParameters, RadiaTranslucencyConstants>;

graphics::PipelineBindingNames RadiaTranslucencyNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = RadiaWorldProbeTableName;
    names.bufferViews[1] = RadiaWorldProbeCellsName;
    names.bufferViews[2] = GlobalDistanceFieldClipmapsName;
    names.bufferViews[3] = GlobalDistanceFieldPageTableName;
    names.bufferViews[4] = GlobalDistanceFieldPageObjectsName;
    names.bufferViews[5] = RadiaCardsName;
    names.bufferViews[6] = RadiaMeshCardsName;
    names.bufferViews[7] = RadiaPagesName;
    names.bufferViews[8] = RadiaCardPagesName;
    names.bufferViews[9] = RadiaInstancesName;
    names.bufferViews[10] = RaySceneName;
    names.bufferViews[11] = RayGeometriesName;
    names.bufferViews[12] = RayTrianglesName;
    names.writableTextures[0] = RadiaTranslucencyTargetName;
    names.writableBuffers[1] = RadiaWorldProbeCellsTargetName;
    names.writableTextures[2] = RadiaFrontLayerDepthTargetName;
    return names;
}

bool HasRadiaTranslucencyInputs(const RadiaTranslucencyInputs& inputs) noexcept {
    if (inputs.trace == nullptr || inputs.layout.IsEmpty()) {
        return false;
    }

    const RadiaProbeInputs& trace = *inputs.trace;
    return trace.bindings != nullptr && !trace.sceneDepth.IsNull() && !trace.furthestHzb.IsNull() &&
           inputs.frontLayerDepth.IsNull() == inputs.frontLayerReflection.IsNull() &&
           !trace.globalField.pageObjects.IsNull() && !trace.scene.cards.IsNull() &&
           !trace.surface.depth.IsNull() && trace.surface.size != 0 &&
           !trace.lighting.final.IsNull() && !trace.skyCube.IsNull() && !trace.blueNoise.IsNull();
}

Result<GraphTexture> CreateRadiaTranslucencyVolume(RenderGraph& graph, IntVec2 size,
                                                   const char* name) noexcept {
    return post_pass::CreateTexture(graph, size, 1, graphics::PixelFormat::RGBA16Float, name,
                                    false);
}

ComputeGroupCount RadiaTranslucencyGroupsOf(IntVec2 texels) noexcept {
    return ComputeGroupCount{GroupsFor(static_cast<uint32>(texels.x), RadiaTranslucencyGroup),
                             GroupsFor(static_cast<uint32>(texels.y), RadiaTranslucencyGroup), 1};
}

// 볼륨의 칸마다 thread 하나인 CS의 묶음 수다.
ComputeGroupCount RadiaTranslucencyCellGroups(const RadiaTranslucencyLayout& layout) noexcept {
    return RadiaTranslucencyGroupsOf(IntVec2{layout.cells.x * layout.cells.z, layout.cells.y});
}

// 섞기를 뺀 CS들의 상수다. 섞기는 translucencyFilter.x의 축만 바꾼다.
RadiaTranslucencyConstants
MakeRadiaTranslucencyConstants(const RadiaTranslucencyInputs& inputs) noexcept {
    const RadiaProbeInputs& trace = *inputs.trace;
    const RadiaTranslucencySettings& settings = trace.settings.translucency;
    const RadiaTranslucencyLayout& layout = inputs.layout;
    const uint64 directions = math::Max(settings.rayDirections, 1u);
    uint32 flags =
        settings.temporal && !inputs.previous.IsNull() ? RadiaTranslucencyFlagHistory : 0u;
    flags |= settings.reflections ? RadiaTranslucencyFlagReflections : 0u;
    RadiaTranslucencyConstants constants{};
    constants.translucencyGrid = shader::ShaderUint4{
        static_cast<uint32>(layout.cells.x), static_cast<uint32>(layout.cells.y),
        static_cast<uint32>(layout.cells.z), math::Max(settings.rays, 1u)};
    constants.translucencyControl = shader::ShaderUint4{
        layout.pixelSize,
        settings.temporal ? static_cast<uint32>(trace.frameNumber % directions) : 0u, flags,
        trace.surface.size};
    const Vec3 jitter = RadiaTranslucencyJitterOf(settings, trace.frameNumber);
    constants.translucencyJitter =
        shader::ShaderFloat4{jitter.x, jitter.y, jitter.z, settings.depthOffset};
    constants.translucencyTrace = shader::ShaderFloat4{
        settings.trace ? RadiaMaxTraceDistanceOf(trace.settings, trace.quality) : 0.0f,
        settings.maxRayIntensity, settings.depthOffsetThreshold,
        math::Clamp(settings.historyWeight, 0.0f, 1.0f)};
    const radia_trace::SkyLeak leak = radia_trace::SkyLeakOf(trace);
    constants.translucencyLeak =
        shader::ShaderFloat4{leak.amount.x, leak.amount.y, leak.amount.z, leak.fullDistance};
    const float deviation =
        math::Max(settings.spatialFilterDeviation, RadiaTranslucencyMinDeviation);
    constants.translucencyFilter = shader::ShaderFloat4{
        0.0f, static_cast<float>(settings.spatialFilterSamples),
        1.0f / (2.0f * deviation * deviation), 1.0f / RadiaCachedPreExposureOf(trace.settings)};
    return constants;
}

// CS 하나가 읽는 앞의 볼륨과 쓰는 볼륨이다. 없는 것은 null이다. layerDepth는 옮겨 담는 CS만 쓴다.
struct RadiaTranslucencyStep {
    GraphTexture source;
    GraphTexture target;
    GraphTexture layerDepth{};
};

// CS들이 함께 쓰는 자원이다. CS마다 자원 지도가 자기가 쓰는 것만 고른다.
Result<RadiaTranslucencyParameters*>
MakeRadiaTranslucencyParameters(RenderGraph& graph, const RadiaTranslucencyInputs& inputs,
                                const RadiaTranslucencyStep& step) noexcept {
    using Out = Result<RadiaTranslucencyParameters*>;
    auto* parameters = graph.AllocateParameters<RadiaTranslucencyParameters>();
    if (parameters == nullptr) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    const RadiaProbeInputs& trace = *inputs.trace;
    const auto linearClamp = post_pass::BilinearSampler(graphics::AddressMode::Clamp);
    radia_lighting::GraphViews views(graph);
    parameters->sceneDepth.view = views.Read(trace.sceneDepth);
    parameters->radiaFurthestHzb.view = views.Read(trace.furthestHzb);
    parameters->radiaProbeNoise.view = views.Read(trace.blueNoise);
    if (!step.source.IsNull()) {
        parameters->radiaTranslucencyVolume.view = views.Read(step.source);
    }

    // 이력이 없으면 표지가 꺼져 있어 읽지 않는다.
    parameters->radiaPreviousTranslucency.texture =
        inputs.previous.IsNull() ? step.source : inputs.previous;
    parameters->radiaPreviousTranslucency.sampler = linearClamp;
    FillGlobalDistanceFieldBinding(trace.globalField, *parameters);
    parameters->globalDistanceFieldPageObjects.view = trace.globalField.pageObjects;
    radia_trace::FillRaySceneBinding(trace.rayScene, *parameters);
    parameters->radiaCards.view = trace.scene.cards;
    parameters->radiaMeshCards.view = trace.scene.meshCards;
    parameters->radiaPages.view = trace.scene.pages;
    parameters->radiaCardPages.view = trace.scene.cardPages;
    parameters->radiaInstances.view = trace.scene.instances;
    parameters->radiaSurfaceDepth.texture = trace.surface.depth;
    parameters->radiaSurfaceDepth.sampler = radia_lighting::TexelSampler();
    parameters->radiaSurfaceValues.texture = trace.lighting.final;
    parameters->radiaSurfaceValues.sampler = radia_lighting::TexelSampler();
    parameters->radiaSkyCube.texture = trace.skyCube;
    parameters->radiaSkyCube.sampler = SamplerOverride::Of(SkyLightCubeSampler());
    parameters->radiaWorldProbeRadiance.sampler = linearClamp;
    if (!step.target.IsNull()) {
        parameters->radiaTranslucencyTarget.view = views.Write(step.target);
    }

    if (!step.layerDepth.IsNull()) {
        // 앞층이 없으면 읽지 않는다. 묶는 자리만 채운다.
        const bool layer = !inputs.frontLayerDepth.IsNull();
        parameters->sceneDepth.view = views.Read(layer ? inputs.frontLayerDepth : trace.sceneDepth);
        parameters->radiaFrontLayerReflection.view =
            views.Read(layer ? inputs.frontLayerReflection : step.source);
        parameters->radiaFrontLayerDepthTarget.view = views.Write(step.layerDepth);
    }

    auto made = views.Status();
    return made ? Out::Success(parameters) : Out::Failure(made.Error());
}

Result<void> FillRadiaTranslucencyProbes(RenderGraph& graph, const RadiaWorldProbeBinding& probes,
                                         RadiaTranslucencyParameters& parameters) noexcept {
    radia_lighting::GraphViews views(graph);
    parameters.radiaWorldProbeTable.view = probes.table;
    parameters.radiaWorldProbeCells.view = probes.cells;
    parameters.radiaWorldProbeRadiance.texture = probes.radiance;
    parameters.radiaWorldProbeHitDistance.view = views.Read(probes.hitDistance);
    return views.Status();
}

// 볼륨과 반투명의 반사가 읽을 probe를 고른다.
class RadiaTranslucencyMarker final : public RadiaWorldProbeMarker {
public:
    RadiaTranslucencyMarker(const RadiaTranslucencyShaders& shaders,
                            const RadiaTranslucencyInputs& inputs,
                            const RadiaTranslucencyConstants& constants) noexcept
        : shaders_(shaders), inputs_(inputs), constants_(constants) {
    }

    Result<void> Mark(const SceneGpuFrame& frame, GraphBufferView table,
                      GraphBufferView cells) noexcept override {
        auto parameters =
            MakeRadiaTranslucencyParameters(frame.graph, inputs_, RadiaTranslucencyStep{});
        if (!parameters) {
            return Result<void>::Failure(parameters.Error());
        }

        parameters.Value()->radiaWorldProbeTable.view = table;
        parameters.Value()->radiaWorldProbeCellsTarget.view = cells;
        RadiaTranslucencyRecorder recorder(frame, parameters.Value(), constants_,
                                           *inputs_.trace->bindings);
        recorder.Add(shaders_.mark, RadiaTranslucencyNames(), RadiaTranslucencyMarkPassName,
                     RadiaTranslucencyCellGroups(inputs_.layout));
        return recorder.Status();
    }

private:
    const RadiaTranslucencyShaders& shaders_;
    const RadiaTranslucencyInputs& inputs_;
    const RadiaTranslucencyConstants& constants_;
};

// CS 하나를 넣는다. probes가 null이 아니면 world probe도 묶는다.
Result<void> AddRadiaTranslucencyStep(const SceneGpuFrame& frame, const RadiaProbeShaderPass& pass,
                                      TraceScopeName& name, const RadiaTranslucencyInputs& inputs,
                                      const RadiaTranslucencyConstants& constants,
                                      const RadiaTranslucencyStep& step,
                                      const RadiaWorldProbeBinding* probes,
                                      ComputeGroupCount groups) noexcept {
    auto parameters = MakeRadiaTranslucencyParameters(frame.graph, inputs, step);
    if (!parameters) {
        return Result<void>::Failure(parameters.Error());
    }

    if (probes != nullptr) {
        if (auto filled = FillRadiaTranslucencyProbes(frame.graph, *probes, *parameters.Value());
            !filled) {
            return filled;
        }
    }

    RadiaTranslucencyRecorder recorder(frame, parameters.Value(), constants,
                                       *inputs.trace->bindings);
    recorder.Add(pass, RadiaTranslucencyNames(), name, groups);
    return recorder.Status();
}

// 볼륨의 광선을 추적한다. 광선 추적 장면이 있으면 그것을, 없으면 거리장을 추적한다.
Result<void> AddRadiaTranslucencyTrace(const SceneGpuFrame& frame,
                                       const RadiaTranslucencyShaders& shaders,
                                       const RadiaTranslucencyInputs& inputs,
                                       const RadiaTranslucencyConstants& constants,
                                       const RadiaWorldProbeBinding& probes,
                                       GraphTexture volume) noexcept {
    const RadiaRayTracingSettings& rayTracing = inputs.trace->settings.rayTracing;
    const bool rays = radia_trace::TracesRays(
        rayTracing, inputs.trace->rayScene, shaders.rayTrace.shader, rayTracing.translucencyVolume);
    // 광선은 translucencyFilter.x를 장면의 반지름으로 읽는다.
    RadiaTranslucencyConstants traced = constants;
    traced.translucencyFilter.x = inputs.trace->rayScene.radius;
    return AddRadiaTranslucencyStep(frame, rays ? shaders.rayTrace : shaders.trace,
                                    rays ? RadiaTranslucencyRayTracePassName
                                         : RadiaTranslucencyTracePassName,
                                    inputs, traced, RadiaTranslucencyStep{GraphTexture{}, volume},
                                    &probes, RadiaTranslucencyCellGroups(inputs.layout));
}

// 세 축으로 섞는다. volume과 spare를 번갈아 쓰고, 끝나면 volume이 결과다.
Result<void> AddRadiaTranslucencyFilter(const SceneGpuFrame& frame,
                                        const RadiaTranslucencyShaders& shaders,
                                        const RadiaTranslucencyInputs& inputs,
                                        const RadiaTranslucencyConstants& constants,
                                        GraphTexture& volume) noexcept {
    auto spare = CreateRadiaTranslucencyVolume(frame.graph, inputs.layout.TextureSize(),
                                               "RadiaTranslucencyFiltered");
    if (!spare) {
        return Result<void>::Failure(spare.Error());
    }

    RadiaTranslucencyStep step{volume, spare.Value()};
    for (uint32 axis = 0; axis < RadiaTranslucencyAxes; ++axis) {
        RadiaTranslucencyConstants along = constants;
        along.translucencyFilter.x = static_cast<float>(axis);
        auto added = AddRadiaTranslucencyStep(frame, shaders.filter,
                                              RadiaTranslucencyFilterPassName, inputs, along, step,
                                              nullptr, RadiaTranslucencyCellGroups(inputs.layout));
        if (!added) {
            return added;
        }

        const GraphTexture written = step.target;
        step.target = step.source;
        step.source = written;
    }

    volume = step.source;
    return Result<void>::Success();
}

// 볼륨 아래에 붙인 것이 시작하는 줄이다. 0이면 없다.
struct RadiaTranslucencyRows {
    uint32 probes = 0;
    uint32 frontLayer = 0;
};

// 읽는 쪽에 넘기는 배치다.
Result<GraphBufferView> UploadRadiaTranslucencyInfo(RenderGraph& graph,
                                                    const RadiaTranslucencyLayout& layout,
                                                    const RadiaTranslucencyRows& packed) noexcept {
    shader::ShaderFloat4 rows[RadiaTranslucencyInfoRows]{};
    rows[RadiaTranslucencyInfoGrid] = shader::ShaderFloat4{
        static_cast<float>(layout.cells.x), static_cast<float>(layout.cells.y),
        static_cast<float>(layout.cells.z), static_cast<float>(layout.pixelSize)};
    rows[RadiaTranslucencyInfoProbes] = shader::ShaderFloat4{
        static_cast<float>(packed.probes), packed.probes != 0 ? 1.0f : 0.0f,
        static_cast<float>(packed.frontLayer), packed.frontLayer != 0 ? 1.0f : 0.0f};
    return UploadFloat4Buffer(graph, rows, "RadiaTranslucencyInfo");
}

// 볼륨 아래에 probe의 빛(probeAtlas 크기, 0이면 없음)과 앞층의 반사를 붙인다. lighting은 볼륨을
// 받아 붙인 텍스처가 된다.
Result<RadiaTranslucencyRows>
AddRadiaTranslucencyPack(const SceneGpuFrame& frame, const RadiaTranslucencyShaders& shaders,
                         const RadiaTranslucencyInputs& inputs,
                         const RadiaTranslucencyConstants& constants,
                         const RadiaWorldProbeBinding& probes, IntVec2 probeAtlas,
                         RadiaTranslucencyTargets& targets, GraphTexture& lighting) noexcept {
    using Out = Result<RadiaTranslucencyRows>;
    const bool layer = !inputs.frontLayerDepth.IsNull();
    const IntVec2 volume = inputs.layout.TextureSize();
    const IntVec2 view = layer ? inputs.trace->renderSize : IntVec2{0, 0};
    const IntVec2 size{math::Max(volume.x, math::Max(probeAtlas.x, view.x)),
                       volume.y + probeAtlas.y + view.y};
    auto packed = CreateRadiaTranslucencyVolume(frame.graph, size, "RadiaTranslucencyLighting");
    auto depth =
        post_pass::CreateTexture(frame.graph, layer ? view : IntVec2{1, 1}, 1,
                                 graphics::PixelFormat::R32Float, "RadiaFrontLayerDepth", false);
    if (!packed || !depth) {
        return Out::Failure(!packed ? packed.Error() : depth.Error());
    }

    RadiaTranslucencyConstants packing = constants;
    packing.translucencyFilter =
        shader::ShaderFloat4{static_cast<float>(probeAtlas.y), layer ? 1.0f : 0.0f, 0.0f, 0.0f};
    if (auto added = AddRadiaTranslucencyStep(
            frame, shaders.pack, RadiaTranslucencyPackPassName, inputs, packing,
            RadiaTranslucencyStep{lighting, packed.Value(), depth.Value()}, &probes,
            RadiaTranslucencyGroupsOf(size));
        !added) {
        return Out::Failure(added.Error());
    }

    lighting = packed.Value();
    RadiaTranslucencyRows rows;
    rows.probes = probeAtlas.y != 0 ? static_cast<uint32>(volume.y) : 0u;
    if (layer) {
        targets.frontLayerDepth = depth.Value();
        rows.frontLayer = static_cast<uint32>(volume.y + probeAtlas.y);
    }

    return Out::Success(rows);
}

} // namespace

Result<void> OpenRadiaTranslucency(Allocator& allocator, ShaderSet& shaders,
                                   const SharedConstantSlotTable& slots,
                                   RadiaTranslucencyShaders& out) noexcept {
    struct Request {
        const shader::ShaderTypeName& type;
        RadiaProbeShaderPass* target;
    };

    RadiaTranslucencyShaders opened;
    const Request requests[] = {{RadiaTranslucencyMarkComputeType, &opened.mark},
                                {RadiaTranslucencyTraceComputeType, &opened.trace},
                                {RadiaTranslucencyFilterComputeType, &opened.filter},
                                {RadiaTranslucencyTemporalComputeType, &opened.temporal},
                                {RadiaTranslucencyPackComputeType, &opened.pack}};
    const graphics::PipelineBindingNames names = RadiaTranslucencyNames();
    for (const Request& request : requests) {
        auto made = radia_probe::OpenPass<RadiaTranslucencyParameters>(
            allocator, shaders, slots, request.type, 0, names, *request.target);
        if (!made) {
            return made;
        }
    }

    if (auto rays = radia_trace::OpenRayPass<RadiaTranslucencyParameters>(
            allocator, shaders, slots, RadiaTranslucencyRayTraceComputeType, 0, names,
            opened.rayTrace);
        !rays) {
        return rays;
    }

    out = Move(opened);
    return Result<void>::Success();
}

Result<RadiaTranslucencyBinding> MakeEmptyRadiaTranslucency(RenderGraph& graph) noexcept {
    using Out = Result<RadiaTranslucencyBinding>;
    auto grid =
        UploadRadiaTranslucencyInfo(graph, RadiaTranslucencyLayout{}, RadiaTranslucencyRows{});
    auto probes = radia_trace::MakeEmptyWorldProbes(graph);
    if (!grid || !probes) {
        return Out::Failure(!grid ? grid.Error() : probes.Error());
    }

    RadiaTranslucencyBinding binding;
    binding.grid = grid.Value();
    binding.probeTable = probes.Value().table;
    binding.probeCells = probes.Value().cells;
    return Out::Success(binding);
}

Result<RadiaTranslucencyTargets>
AddRadiaTranslucencyPasses(const SceneGpuFrame& frame, const RadiaTranslucencyShaders& shaders,
                           const RadiaLightingShaders& lighting,
                           const RadiaTranslucencyInputs& inputs) noexcept {
    using Out = Result<RadiaTranslucencyTargets>;
    if (!shaders.IsOpen() || !lighting.IsOpen() || !HasRadiaTranslucencyInputs(inputs)) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    const RadiaTranslucencySettings& settings = inputs.trace->settings.translucency;
    const RadiaTranslucencyLayout& layout = inputs.layout;
    const RadiaTranslucencyConstants constants = MakeRadiaTranslucencyConstants(inputs);
    const ComputeGroupCount cellGroups = RadiaTranslucencyCellGroups(layout);
    const bool hasProbes = settings.worldProbe && inputs.worldProbes != nullptr;

    // 1·2. 읽을 world probe를 표시하고 갱신한다. 설정만 이 볼륨의 것으로 바꾼다.
    RadiaProbeInputs probeInputs = *inputs.trace;
    probeInputs.layout = RadiaProbeLayout{};
    probeInputs.settings.worldProbe = RadiaTranslucencyProbesOf(
        inputs.trace->settings,
        RadiaTranslucencyEndDistanceOf(
            settings, RadiaMaxTraceDistanceOf(inputs.trace->settings, inputs.trace->quality)));
    RadiaTranslucencyMarker marker(shaders, inputs, constants);
    auto probes = hasProbes ? inputs.worldProbes->Record(frame, lighting, probeInputs, marker)
                            : radia_trace::MakeEmptyWorldProbes(frame.graph);
    if (!probes) {
        return Out::Failure(probes.Error());
    }

    // 3·4. 추적하고 이웃 칸과 섞는다.
    auto volume = CreateRadiaTranslucencyVolume(frame.graph, layout.TextureSize(),
                                                RadiaTranslucencyVolumeLabel);
    if (!volume) {
        return Out::Failure(volume.Error());
    }

    RadiaTranslucencyTargets targets;
    targets.layout = layout;
    targets.binding.volume = volume.Value();
    if (auto added = AddRadiaTranslucencyTrace(frame, shaders, inputs, constants, probes.Value(),
                                               targets.binding.volume);
        !added) {
        return Out::Failure(added.Error());
    }

    if (settings.spatialFilter) {
        if (auto added = AddRadiaTranslucencyFilter(frame, shaders, inputs, constants,
                                                    targets.binding.volume);
            !added) {
            return Out::Failure(added.Error());
        }
    }

    // 5. 지난 프레임과 섞는다.
    GraphTexture result = targets.binding.volume;
    if (settings.temporal) {
        auto accumulated = CreateRadiaTranslucencyVolume(frame.graph, layout.TextureSize(),
                                                         "RadiaTranslucencyAccumulated");
        if (!accumulated) {
            return Out::Failure(accumulated.Error());
        }

        targets.accumulated = accumulated.Value();
        if (auto added = AddRadiaTranslucencyStep(
                frame, shaders.temporal, RadiaTranslucencyTemporalPassName, inputs, constants,
                RadiaTranslucencyStep{result, targets.accumulated}, nullptr, cellGroups);
            !added) {
            return Out::Failure(added.Error());
        }

        result = targets.accumulated;
    }

    // 6. 반사가 읽을 world probe의 빛과 앞층의 반사를 볼륨 아래에 옮겨 담는다.
    RadiaTranslucencyRows rows;
    const bool readsProbes = hasProbes && settings.reflections;
    if (readsProbes || !inputs.frontLayerDepth.IsNull()) {
        const IntVec2 atlas =
            readsProbes ? MakeRadiaWorldProbeLayout(probeInputs.settings, probeInputs.layout.rays)
                              .RadianceAtlasSize()
                        : IntVec2{0, 0};
        auto packed = AddRadiaTranslucencyPack(frame, shaders, inputs, constants, probes.Value(),
                                               atlas, targets, result);
        if (!packed) {
            return Out::Failure(packed.Error());
        }

        rows = packed.Value();
    }

    auto grid = UploadRadiaTranslucencyInfo(frame.graph, layout, rows);
    if (!grid) {
        return Out::Failure(grid.Error());
    }

    targets.binding.lighting = result;
    targets.binding.grid = grid.Value();
    targets.binding.probeTable = probes.Value().table;
    targets.binding.probeCells = probes.Value().cells;
    return Out::Success(targets);
}

} // namespace rocks::render
