#include <Renderer/RadiaWorldProbeGpu.h>

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Platform/Memory.h>
#include <RenderBase/ComputeDispatch.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/InstanceCullingGpu.h>
#include <Renderer/RendererRadia.h>
#include <Renderer/SceneGpuFrame.h>
#include <Renderer/SkyLightGpu.h>
#include <RendererShaders/RadiaShaderTypes.h>
#include <RendererShaders/RadiaWorldProbeShaderParameters.h>
#include <RendererShaders/RadiaWorldProbeShaderParameters.shaderparams.h>
#include <RendererShaders/RaySceneShaderTypes.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <Shared/RadiaLightingLayout.h>
#include <Shared/RadiaProbeLayout.h>
#include <Shared/RadiaWorldProbeLayout.h>
#include <Shared/RaySceneLayout.h>

#include "DistanceFieldBindings.h"
#include "EngineComputeDispatch.h"
#include "OwnedBuffer.h"
#include "PostPassHelpers.h"
#include "RadiaHitLightingPasses.h"
#include "RadiaLightingPasses.h"
#include "RadiaProbePasses.h"
#include "RadiaRayBindings.h"
#include "RadiaTraceBindings.h"

namespace rocks::render {

namespace {

TraceScopeName WorldProbeClearPassName("Renderer.RadiaWorldProbeClear");
TraceScopeName WorldProbeMarkPassName("Renderer.RadiaWorldProbeMark");
TraceScopeName WorldProbeReusePassName("Renderer.RadiaWorldProbeReuse");
TraceScopeName WorldProbeAllocatePassName("Renderer.RadiaWorldProbeAllocate");
TraceScopeName WorldProbeSettlePassName("Renderer.RadiaWorldProbeSettle");
TraceScopeName WorldProbeRankPassName("Renderer.RadiaWorldProbeRank");
TraceScopeName WorldProbeBudgetPassName("Renderer.RadiaWorldProbeBudget");
TraceScopeName WorldProbeSelectPassName("Renderer.RadiaWorldProbeSelect");
TraceScopeName WorldProbeTracePassName("Renderer.RadiaWorldProbeTrace");
TraceScopeName WorldProbeRayTracePassName("Renderer.RadiaWorldProbeRayTrace");
TraceScopeName WorldProbeRayRecordPassName("Renderer.RadiaWorldProbeRayRecord");
TraceScopeName WorldProbeRayResolvePassName("Renderer.RadiaWorldProbeRayResolve");
TraceScopeName WorldProbeFilterPassName("Renderer.RadiaWorldProbeFilter");

constexpr char WorldProbeCellsLabel[] = "RadiaWorldProbeCells";
constexpr char WorldProbeStateLabel[] = "RadiaWorldProbeState";
constexpr char WorldProbeTracedLabel[] = "RadiaWorldProbeTracedRadiance";
constexpr char WorldProbeDistanceLabel[] = "RadiaWorldProbeHitDistance";
constexpr char WorldProbeRadianceLabel[] = "RadiaWorldProbeRadiance";

// 칸을 훑는 CS의 묶음 크기와, 섞는 CS가 한 번에 도는 texel의 한 변이다.
constexpr uint32 WorldProbeCellGroup = 64;
constexpr uint32 WorldProbeFilterGroup = 8;
constexpr uint32 WorldProbeTableRows =
    RadiaWorldProbeTableHead + RadiaWorldProbeClipmapLimit * RadiaWorldProbeClipmapRows;

using WorldProbeRecorder =
    radia_probe::Recorder<RadiaWorldProbeParameters, RadiaWorldProbeConstants>;

graphics::PipelineBindingNames WorldProbeNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = RadiaProbeCountsName;
    names.bufferViews[1] = RadiaWorldProbeTableName;
    names.bufferViews[2] = RadiaWorldProbeCellsName;
    names.bufferViews[3] = RadiaWorldProbePreviousCellsName;
    names.bufferViews[4] = RadiaWorldProbeWorkName;
    names.bufferViews[5] = RadiaWorldProbeTracesName;
    names.bufferViews[6] = RadiaWorldProbeTilesName;
    names.bufferViews[7] = GlobalDistanceFieldClipmapsName;
    names.bufferViews[8] = GlobalDistanceFieldPageTableName;
    names.bufferViews[9] = GlobalDistanceFieldPageObjectsName;
    names.bufferViews[10] = RadiaCardsName;
    names.bufferViews[11] = RadiaMeshCardsName;
    names.bufferViews[12] = RadiaPagesName;
    names.bufferViews[13] = RadiaCardPagesName;
    names.bufferViews[14] = RadiaInstancesName;
    names.writableBuffers[0] = RadiaWorldProbeCellsTargetName;
    names.writableBuffers[1] = RadiaWorldProbeStateTargetName;
    names.writableBuffers[2] = RadiaWorldProbeWorkTargetName;
    names.writableBuffers[3] = RadiaWorldProbeTracesTargetName;
    names.writableBuffers[4] = RadiaWorldProbeTilesTargetName;
    names.writableTextures[5] = RadiaWorldProbeTracedRadianceTargetName;
    names.writableTextures[6] = RadiaWorldProbeHitDistanceTargetName;
    names.writableTextures[7] = RadiaWorldProbeRadianceTargetName;
    return names;
}

// 광선을 추적하는 CS는 전역 거리장 셋 대신 광선 추적 장면을 읽는다. 읽는 버퍼의 이름은
// 열여섯까지다. 추적이 끝난 단계는 장면 대신 적힌 히트를 읽는다.
radia_trace::RayStageNames WorldProbeRayNames() noexcept {
    radia_trace::RayStageNames names;
    names.trace = WorldProbeNames();
    names.trace.bufferViews[7] = RaySceneName;
    names.trace.bufferViews[8] = RayGeometriesName;
    names.trace.bufferViews[9] = RayTrianglesName;
    names.record = radia_trace::RecordNames(names.trace);
    names.resolve = WorldProbeNames();
    names.resolve.bufferViews[7] = RayHitsName;
    names.resolve.bufferViews[8] = RayHitPlacesName;
    names.resolve.bufferViews[9] = RayHitLightsName;
    return names;
}

// 고른 타일의 광선을 광선 추적 장면에 쏜다. 타일 하나가 광선 RayHitGroupSize개다.
Result<void> AddWorldProbeRays(const SceneGpuFrame& frame, const RadiaRayTracePasses& passes,
                               const RadiaProbeInputs& inputs,
                               const RadiaWorldProbeParameters& parameters,
                               const RadiaWorldProbeConstants& constants, GraphBuffer arguments,
                               uint32 tiles) noexcept {
    const radia_trace::RayStageNames names = WorldProbeRayNames();
    const engine_compute::IndirectGroups groups{arguments, RadiaLightingArgumentsPerElement};
    const uint64 rays = uint64{tiles} * RayHitGroupSize;
    WorldProbeRecorder recorder(frame, &parameters, constants, *inputs.bindings);
    const RadiaRayLighting lighting =
        RadiaRayLightingOf(inputs.settings.rayTracing, inputs.quality);
    if (!radia_trace::ShadesHits(frame, inputs, passes, ProbesShadeHits(lighting), rays)) {
        recorder.Add(passes.trace, names.trace, WorldProbeRayTracePassName, ComputeGroupCount{},
                     groups);
        return recorder.Status();
    }

    auto streams = radia_trace::CreateHitStreams(frame.graph, rays);
    auto* const staged = frame.graph.AllocateParameters<RadiaWorldProbeParameters>();
    if (!streams || staged == nullptr) {
        return Result<void>::Failure(!streams ? streams.Error() : ErrorCode::OutOfMemory);
    }

    *staged = parameters;
    radia_lighting::GraphViews views(frame.graph);
    radia_trace::FillHitStreams(streams.Value(), views, *staged);
    if (auto made = views.Status(); !made) {
        return made;
    }

    recorder.SetParameters(staged);
    recorder.Add(passes.record, names.record, WorldProbeRayRecordPassName, ComputeGroupCount{},
                 groups);
    if (auto added = recorder.Status(); !added) {
        return added;
    }

    if (auto lit = radia_trace::AddHitLighting(frame, inputs, streams.Value(), rays,
                                               RayHitGroups{groups.buffer, groups.offset}, {});
        !lit) {
        return lit;
    }

    recorder.Add(passes.resolve, names.resolve, WorldProbeRayResolvePassName, ComputeGroupCount{},
                 groups);
    return recorder.Status();
}

uint64 WorldProbeStateUints(const RadiaWorldProbeLayout& layout) noexcept {
    return RadiaWorldProbeStateHeadUints + uint64{RadiaWorldProbeStateArrays} * layout.MaxProbes();
}

// 셰이더가 읽는 자리의 표다(Shared/RadiaWorldProbeLayout.h). 모서리는 카메라에 상대적이다.
Result<GraphBufferView> UploadWorldProbeTable(RenderGraph& graph,
                                              const RadiaWorldProbeSettings& settings,
                                              const RadiaWorldProbePlacement& placement,
                                              const Vec3d& cameraLocation) noexcept {
    const RadiaWorldProbeLayout& layout = placement.Layout();
    shader::ShaderFloat4 rows[WorldProbeTableRows]{};
    rows[RadiaWorldProbeTableCounts] = shader::ShaderFloat4{
        static_cast<float>(layout.clipmaps), static_cast<float>(layout.grid),
        static_cast<float>(layout.atlasProbes), static_cast<float>(layout.rays)};
    rows[RadiaWorldProbeTableReading] =
        shader::ShaderFloat4{settings.reprojectionRadius, 1.0f / layout.cachedPreExposure,
                             1.0f / static_cast<float>(layout.RadianceAtlasSize().x), 0.0f};
    for (uint32 index = 0; index < layout.clipmaps; ++index) {
        const RadiaWorldProbeClipmap& clipmap = placement.Clipmap(index);
        const Vec3d corner = clipmap.corner - cameraLocation;
        const uint32 row = RadiaWorldProbeTableHead + index * RadiaWorldProbeClipmapRows;
        rows[row + RadiaWorldProbeClipmapCorner] = shader::ShaderFloat4{
            static_cast<float>(corner.x), static_cast<float>(corner.y),
            static_cast<float>(corner.z), static_cast<float>(layout.CellSize(index))};
        rows[row + RadiaWorldProbeClipmapMoved] = shader::ShaderFloat4{
            static_cast<float>(clipmap.moved[0]), static_cast<float>(clipmap.moved[1]),
            static_cast<float>(clipmap.moved[2]), static_cast<float>(layout.StartDistance(index))};
    }

    return UploadFloat4Buffer(graph, rows, "RadiaWorldProbeTable");
}

RadiaWorldProbeConstants MakeWorldProbeConstants(const RadiaProbeInputs& inputs,
                                                 const RadiaWorldProbePlacement& placement,
                                                 const RadiaWorldProbeBudget& budget) noexcept {
    const RadiaWorldProbeSettings& settings = inputs.settings.worldProbe;
    const RadiaWorldProbeLayout& layout = placement.Layout();
    RadiaWorldProbeConstants constants{};
    constants.worldProbeGrid =
        shader::ShaderUint4{layout.grid, layout.clipmaps, layout.atlasProbes, layout.rays};
    constants.worldProbeUpdate =
        shader::ShaderUint4{placement.Number(), settings.keepFrames, budget.cost,
                            settings.spatialFilter ? RadiaWorldProbeFlagFilter : 0u};
    constants.worldProbeScreen = shader::ShaderUint4{
        static_cast<uint32>(inputs.layout.ProbeAtlasSize().x), inputs.layout.maxProbes,
        inputs.surface.size, platform::BitCast<uint32>(inputs.rayScene.radius)};
    constants.worldProbeTrace = shader::ShaderFloat4{
        RadiaMaxTraceDistanceOf(inputs.settings, inputs.quality), settings.downsampleDistance,
        layout.cachedPreExposure, math::DegreesToRadians(settings.spatialFilterMaxHitAngle)};
    return constants;
}

} // namespace

struct RadiaWorldProbeGpu::Work {
    GraphBuffer cells;
    GraphBuffer previousCells;
    GraphBuffer state;
    GraphTexture tracedRadiance;
    GraphTexture hitDistance;
    GraphTexture radiance;
    GraphBuffer work;
    GraphBuffer traces;
    GraphBuffer tiles;
    GraphBuffer traceArguments;
    GraphBuffer tileArguments;
    GraphBufferView table;

    // 한 갱신 동안만 쓰는 버퍼를 만든다.
    Result<void> CreateLists(RenderGraph& graph, const RadiaWorldProbeBudget& budget) noexcept {
        struct Request {
            GraphBuffer* target;
            uint64 uints;
            const char* name;
            bool indirect;
        };

        constexpr uint64 ArgumentUints = RadiaLightingArgumentsBytes / sizeof(uint32);
        const Request requests[] = {
            {&work, RadiaWorldProbeWorkUints, "RadiaWorldProbeWork", false},
            {&traces, uint64{budget.traces} * RadiaWorldProbeTraceUints, "RadiaWorldProbeTraces",
             false},
            {&tiles, budget.tiles, "RadiaWorldProbeTiles", false},
            {&traceArguments, ArgumentUints, "RadiaWorldProbeTraceArguments", true},
            {&tileArguments, ArgumentUints, "RadiaWorldProbeTileArguments", true}};
        for (const Request& request : requests) {
            auto made = radia_lighting::CreateRawBuffer(graph, request.uints, request.name,
                                                        request.indirect);
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            *request.target = made.Value();
        }

        return Result<void>::Success();
    }

    // 칸은 "없음", 작업은 0에서 시작한다. 처음부터 만들면 지난 칸도 "없음"이고 상태도 0이다.
    Result<void> Clear(RenderGraph& graph, bool resets) const noexcept {
        radia_lighting::GraphViews views(graph);
        const GraphBufferView none[] = {views.Write(cells), views.Write(previousCells)};
        const GraphBufferView zeros[] = {views.Write(work), views.Write(state)};
        if (auto made = views.Status(); !made) {
            return made;
        }

        const usize count = resets ? 2 : 1;
        if (auto cleared = engine_compute::AddRawClear(
                graph, Span<const GraphBufferView>(none, count), RadiaWorldProbeNone,
                WorldProbeClearPassName, "The Radia world probe cells");
            !cleared) {
            return cleared;
        }

        return engine_compute::AddRawClear(graph, Span<const GraphBufferView>(zeros, count), 0u,
                                           WorldProbeClearPassName, "The Radia world probe lists");
    }

    // CS들이 함께 쓰는 자원이다. CS마다 자원 지도가 자기가 쓰는 것만 고른다.
    Result<const RadiaWorldProbeParameters*>
    MakeParameters(RenderGraph& graph, const RadiaProbeInputs& inputs,
                   const RadiaProbeTargets& targets) const noexcept {
        using Out = Result<const RadiaWorldProbeParameters*>;
        auto* parameters = graph.AllocateParameters<RadiaWorldProbeParameters>();
        if (parameters == nullptr) {
            return Out::Failure(ErrorCode::OutOfMemory);
        }

        radia_lighting::GraphViews views(graph);
        // 화면 probe가 없으면 그것을 읽는 CS도 부르지 않는다.
        if (!targets.position.IsNull()) {
            parameters->radiaProbePosition.view = views.Read(targets.position);
            parameters->radiaProbeCounts.view = views.Read(targets.counts);
        }

        parameters->radiaWorldProbeTable.view = table;
        parameters->radiaWorldProbeCells.view = views.Read(cells);
        parameters->radiaWorldProbePreviousCells.view = views.Read(previousCells);
        parameters->radiaWorldProbeWork.view = views.Read(work);
        parameters->radiaWorldProbeTraces.view = views.Read(traces);
        parameters->radiaWorldProbeTiles.view = views.Read(tiles);
        parameters->radiaWorldProbeTracedRadiance.view = views.Read(tracedRadiance);
        parameters->radiaWorldProbeHitDistance.view = views.Read(hitDistance);

        FillGlobalDistanceFieldBinding(inputs.globalField, *parameters);
        parameters->globalDistanceFieldPageObjects.view = inputs.globalField.pageObjects;
        radia_trace::FillRaySceneBinding(inputs.rayScene, *parameters);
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

        parameters->radiaWorldProbeCellsTarget.view = views.Write(cells);
        parameters->radiaWorldProbeStateTarget.view = views.Write(state);
        parameters->radiaWorldProbeWorkTarget.view = views.Write(work);
        parameters->radiaWorldProbeTracesTarget.view = views.Write(traces);
        parameters->radiaWorldProbeTilesTarget.view = views.Write(tiles);
        parameters->radiaWorldProbeTracedRadianceTarget.view = views.Write(tracedRadiance);
        parameters->radiaWorldProbeHitDistanceTarget.view = views.Write(hitDistance);
        parameters->radiaWorldProbeRadianceTarget.view = views.Write(radiance);
        auto made = views.Status();
        return made ? Out::Success(parameters) : Out::Failure(made.Error());
    }

    // 추적할 probe와 타일의 수를 간접 dispatch 인자로 바꾼다.
    Result<void> AddArguments(const SceneGpuFrame& frame, const RadiaLightingShaders& lighting,
                              const RadiaWorldProbeLayout& layout) const noexcept {
        const uint32 filterSide = GroupsFor(layout.rays + 2, WorldProbeFilterGroup);
        radia_lighting::ArgumentsRequest request;
        request.counts = work;
        request.count = 1;
        request.target = tileArguments;
        request.firstState = RadiaWorldProbeWorkTiles;
        if (auto added = radia_lighting::AddArgumentsPass(frame, lighting, request); !added) {
            return added;
        }

        request.target = traceArguments;
        request.firstState = RadiaWorldProbeWorkTraces;
        request.multiplier = filterSide * filterSide;
        return radia_lighting::AddArgumentsPass(frame, lighting, request);
    }
};

Result<void> OpenRadiaWorldProbes(Allocator& allocator, ShaderSet& shaders,
                                  const SharedConstantSlotTable& slots,
                                  RadiaWorldProbeShaders& out) noexcept {
    struct Request {
        const shader::ShaderTypeName& type;
        RadiaProbeShaderPass* target;
    };

    RadiaWorldProbeShaders opened;
    const Request requests[] = {{RadiaWorldProbeMarkComputeType, &opened.mark},
                                {RadiaWorldProbeReuseComputeType, &opened.reuse},
                                {RadiaWorldProbeAllocateComputeType, &opened.allocate},
                                {RadiaWorldProbeSettleComputeType, &opened.settle},
                                {RadiaWorldProbeRankComputeType, &opened.rank},
                                {RadiaWorldProbeBudgetComputeType, &opened.budget},
                                {RadiaWorldProbeSelectComputeType, &opened.select},
                                {RadiaWorldProbeTraceComputeType, &opened.trace},
                                {RadiaWorldProbeFilterComputeType, &opened.filter}};
    const graphics::PipelineBindingNames names = WorldProbeNames();
    for (const Request& request : requests) {
        auto made = radia_probe::OpenPass<RadiaWorldProbeParameters>(
            allocator, shaders, slots, request.type, 0, names, *request.target);
        if (!made) {
            return made;
        }
    }

    if (auto rays = radia_trace::OpenRayTracePasses<RadiaWorldProbeParameters>(
            allocator, shaders, slots, RadiaWorldProbeRayTraceComputeType, WorldProbeRayNames(),
            opened.rayTrace);
        !rays) {
        return rays;
    }

    out = Move(opened);
    return Result<void>::Success();
}

void RadiaWorldProbeGpu::SetShaders(RadiaWorldProbeShaders&& shaders) noexcept {
    shaders_ = Move(shaders);
}

RadiaWorldProbeGpu::ViewEntry* RadiaWorldProbeGpu::FindEntry(RenderSceneId scene,
                                                             ViewId view) noexcept {
    for (ViewEntry& entry : views_) {
        if (entry.scene == scene && entry.view == view) {
            return &entry;
        }
    }

    return nullptr;
}

void RadiaWorldProbeGpu::ReleaseEntry(ViewEntry& entry, Array<RenderHandle>& retired) noexcept {
    HandBackResource(entry.cells[0], retired, WorldProbeCellsLabel);
    HandBackResource(entry.cells[1], retired, WorldProbeCellsLabel);
    HandBackResource(entry.state, retired, WorldProbeStateLabel);
    HandBackResource(entry.tracedRadiance, retired, WorldProbeTracedLabel);
    HandBackResource(entry.hitDistance, retired, WorldProbeDistanceLabel);
    HandBackResource(entry.radiance, retired, WorldProbeRadianceLabel);
}

bool RadiaWorldProbeGpu::IsReady(const RenderHandleTable& handles,
                                 const ViewEntry& entry) noexcept {
    for (const RenderHandle& handle : {entry.cells[0], entry.cells[1], entry.state,
                                       entry.tracedRadiance, entry.hitDistance, entry.radiance}) {
        if (handle.IsNull()) {
            return false;
        }

        const auto state = handles.State(handle);
        if (!state || state.Value() != RenderResourceState::Ready) {
            return false;
        }
    }

    return true;
}

Result<void> RadiaWorldProbeGpu::CreateResources(const SceneGpuFrame& frame,
                                                 const RadiaWorldProbeLayout& layout,
                                                 ViewEntry& entry, Work& work) noexcept {
    struct BufferRequest {
        uint64 uints;
        const char* name;
        GraphBuffer* graph;
        RenderHandle* handle;
    };

    struct TextureRequest {
        IntVec2 size;
        graphics::PixelFormat format;
        const char* name;
        GraphTexture* graph;
        RenderHandle* handle;
    };

    const uint32 next = 1 - entry.current;
    const BufferRequest buffers[] = {
        {layout.CellCount(), WorldProbeCellsLabel, &work.cells, &entry.cells[next]},
        {layout.CellCount(), WorldProbeCellsLabel, &work.previousCells,
         &entry.cells[entry.current]},
        {WorldProbeStateUints(layout), WorldProbeStateLabel, &work.state, &entry.state}};
    for (const BufferRequest& request : buffers) {
        auto made = radia_lighting::CreateRawBuffer(frame.graph, request.uints, request.name);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        auto exported =
            frame.graph.ExportBuffer(made.Value(), graphics::ResourceAccess::SrvCompute);
        if (!exported) {
            return Result<void>::Failure(exported.Error());
        }

        *request.graph = made.Value();
        *request.handle = exported.Value();
    }

    const TextureRequest textures[] = {
        {layout.TracedAtlasSize(), graphics::PixelFormat::RG11B10Ufloat, WorldProbeTracedLabel,
         &work.tracedRadiance, &entry.tracedRadiance},
        {layout.TracedAtlasSize(), graphics::PixelFormat::R16Float, WorldProbeDistanceLabel,
         &work.hitDistance, &entry.hitDistance},
        {layout.RadianceAtlasSize(), graphics::PixelFormat::RG11B10Ufloat, WorldProbeRadianceLabel,
         &work.radiance, &entry.radiance}};
    for (const TextureRequest& request : textures) {
        auto made =
            post_pass::CreateTexture(frame.graph, request.size, 1, request.format, request.name);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        auto exported =
            frame.graph.ExportTexture(made.Value(), graphics::ResourceAccess::SrvCompute);
        if (!exported) {
            return Result<void>::Failure(exported.Error());
        }

        *request.graph = made.Value();
        *request.handle = exported.Value();
    }

    return Result<void>::Success();
}

Result<void> RadiaWorldProbeGpu::ImportResources(const SceneGpuFrame& frame, const ViewEntry& entry,
                                                 Work& work) noexcept {
    struct BufferRequest {
        RenderHandle handle;
        const char* name;
        GraphBuffer* graph;
    };

    struct TextureRequest {
        RenderHandle handle;
        const char* name;
        GraphTexture* graph;
    };

    const BufferRequest buffers[] = {
        {entry.cells[1 - entry.current], WorldProbeCellsLabel, &work.cells},
        {entry.cells[entry.current], WorldProbeCellsLabel, &work.previousCells},
        {entry.state, WorldProbeStateLabel, &work.state}};
    for (const BufferRequest& request : buffers) {
        auto imported = frame.graph.ImportBuffer(request.handle, request.name);
        if (!imported) {
            return Result<void>::Failure(imported.Error());
        }

        *request.graph = imported.Value();
    }

    const TextureRequest textures[] = {
        {entry.tracedRadiance, WorldProbeTracedLabel, &work.tracedRadiance},
        {entry.hitDistance, WorldProbeDistanceLabel, &work.hitDistance},
        {entry.radiance, WorldProbeRadianceLabel, &work.radiance}};
    for (const TextureRequest& request : textures) {
        auto imported = frame.graph.ImportTexture(request.handle, request.name);
        if (!imported) {
            return Result<void>::Failure(imported.Error());
        }

        *request.graph = imported.Value();
    }

    return Result<void>::Success();
}

void RadiaWorldProbeGpu::Collect(const SceneGpuFrame& frame) noexcept {
    for (usize index = views_.Size(); index-- > 0;) {
        ViewEntry& entry = views_[index];
        if (frame.number > entry.lastFrame + RadiaKeepFrames) {
            ReleaseEntry(entry, frame.retired);
            (void)views_.TryRemoveAtSwap(index);
        }
    }
}

Result<RadiaWorldProbeBinding>
RadiaWorldProbeGpu::Record(const SceneGpuFrame& frame, const RadiaLightingShaders& lighting,
                           const RadiaProbeInputs& inputs,
                           const RadiaProbeTargets& targets) noexcept {
    if (targets.position.IsNull() || targets.arguments.IsNull()) {
        return Result<RadiaWorldProbeBinding>::Failure(ErrorCode::InvalidArgument);
    }

    return Update(frame, lighting, inputs, targets, nullptr);
}

Result<RadiaWorldProbeBinding> RadiaWorldProbeGpu::Record(const SceneGpuFrame& frame,
                                                          const RadiaLightingShaders& lighting,
                                                          const RadiaProbeInputs& inputs,
                                                          RadiaWorldProbeMarker& marker) noexcept {
    return Update(frame, lighting, inputs, RadiaProbeTargets{}, &marker);
}

Result<RadiaWorldProbeBinding> RadiaWorldProbeGpu::Update(const SceneGpuFrame& frame,
                                                          const RadiaLightingShaders& lighting,
                                                          const RadiaProbeInputs& inputs,
                                                          const RadiaProbeTargets& targets,
                                                          RadiaWorldProbeMarker* marker) noexcept {
    using Out = Result<RadiaWorldProbeBinding>;
    if (!shaders_.IsOpen() || !lighting.IsOpen() || inputs.bindings == nullptr) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    ViewEntry* entry = FindEntry(inputs.sceneId, inputs.view);
    if (entry == nullptr) {
        ViewEntry made;
        made.scene = inputs.sceneId;
        made.view = inputs.view;
        if (auto pushed = views_.TryPushBack(made); !pushed) {
            return Out::Failure(pushed.Error());
        }

        entry = &views_.Last();
    } else if (entry->lastFrame == frame.number) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    entry->lastFrame = frame.number;
    auto updated = UpdateView(frame, lighting, inputs, targets, marker, *entry);
    if (!updated) {
        // 일부만 갱신한 상태를 잇지 않는다.
        entry->placement.Invalidate();
    }

    return updated;
}

Result<RadiaWorldProbeBinding>
RadiaWorldProbeGpu::UpdateView(const SceneGpuFrame& frame, const RadiaLightingShaders& lighting,
                               const RadiaProbeInputs& inputs, const RadiaProbeTargets& targets,
                               RadiaWorldProbeMarker* marker, ViewEntry& entry) noexcept {
    using Out = Result<RadiaWorldProbeBinding>;
    const RadiaWorldProbeLayout layout =
        MakeRadiaWorldProbeLayout(inputs.settings, inputs.layout.rays);
    const bool ready = entry.placement.Layout() == layout && IsReady(frame.handles, entry);
    if (!ready) {
        ReleaseEntry(entry, frame.retired);
        entry.placement.Invalidate();
    }

    entry.placement.Update(layout, inputs.cameraLocation);
    const bool resets = entry.placement.Resets();
    Work work;
    if (auto made = ready ? ImportResources(frame, entry, work)
                          : CreateResources(frame, layout, entry, work);
        !made) {
        return Out::Failure(made.Error());
    }

    const RadiaWorldProbeSettings& settings = inputs.settings.worldProbe;
    const RadiaWorldProbeBudget budget =
        RadiaWorldProbeBudgetOf(settings, layout, inputs.quality.finalGatherLightingUpdateSpeed);
    if (auto made = work.CreateLists(frame.graph, budget); !made) {
        return Out::Failure(made.Error());
    }

    auto table =
        UploadWorldProbeTable(frame.graph, settings, entry.placement, inputs.cameraLocation);
    if (!table) {
        return Out::Failure(table.Error());
    }

    work.table = table.Value();
    if (auto cleared = work.Clear(frame.graph, resets); !cleared) {
        return Out::Failure(cleared.Error());
    }

    auto parameters = work.MakeParameters(frame.graph, inputs, targets);
    if (!parameters) {
        return Out::Failure(parameters.Error());
    }

    const graphics::PipelineBindingNames names = WorldProbeNames();
    const RadiaWorldProbeConstants constants =
        MakeWorldProbeConstants(inputs, entry.placement, budget);
    const ComputeGroupCount cells =
        WrapGroupCount(GroupsFor(layout.CellCount(), WorldProbeCellGroup));
    const ComputeGroupCount one{1, 1, 1};
    WorldProbeRecorder recorder(frame, parameters.Value(), constants, *inputs.bindings);
    if (marker == nullptr) {
        recorder.Add(shaders_.mark, names, WorldProbeMarkPassName, ComputeGroupCount{},
                     engine_compute::IndirectGroups{targets.arguments, RadiaProbeGroupArguments});
    } else {
        auto written =
            radia_lighting::RawView(frame.graph, work.cells, graphics::ViewAccess::ReadWrite);
        if (!written) {
            return Out::Failure(written.Error());
        }

        if (auto marked = marker->Mark(frame, work.table, written.Value()); !marked) {
            return Out::Failure(marked.Error());
        }
    }

    if (!resets) {
        recorder.Add(shaders_.reuse, names, WorldProbeReusePassName, cells);
    }

    recorder.Add(shaders_.allocate, names, WorldProbeAllocatePassName, cells);
    recorder.Add(shaders_.settle, names, WorldProbeSettlePassName, one);
    recorder.Add(shaders_.rank, names, WorldProbeRankPassName, cells);
    recorder.Add(shaders_.budget, names, WorldProbeBudgetPassName, one);
    recorder.Add(shaders_.select, names, WorldProbeSelectPassName, cells);
    if (auto added = recorder.Status(); !added) {
        return Out::Failure(added.Error());
    }

    if (auto added = work.AddArguments(frame, lighting, layout); !added) {
        return Out::Failure(added.Error());
    }

    const RadiaRayTracingSettings& rayTracing = inputs.settings.rayTracing;
    if (radia_trace::TracesRays(rayTracing, inputs.rayScene, shaders_.rayTrace.trace.shader,
                                rayTracing.worldProbes)) {
        auto added = AddWorldProbeRays(frame, shaders_.rayTrace, inputs, *parameters.Value(),
                                       constants, work.tileArguments, budget.tiles);
        if (!added) {
            return Out::Failure(added.Error());
        }
    } else {
        recorder.Add(
            shaders_.trace, names, WorldProbeTracePassName, ComputeGroupCount{},
            engine_compute::IndirectGroups{work.tileArguments, RadiaLightingArgumentsPerElement});
    }

    recorder.Add(
        shaders_.filter, names, WorldProbeFilterPassName, ComputeGroupCount{},
        engine_compute::IndirectGroups{work.traceArguments, RadiaLightingArgumentsPerElement});
    if (auto added = recorder.Status(); !added) {
        return Out::Failure(added.Error());
    }

    auto read = radia_lighting::RawView(frame.graph, work.cells, graphics::ViewAccess::Read);
    if (!read) {
        return Out::Failure(read.Error());
    }

    entry.current = 1 - entry.current;
    RadiaWorldProbeBinding binding;
    binding.table = work.table;
    binding.cells = read.Value();
    binding.radiance = work.radiance;
    binding.hitDistance = work.hitDistance;
    return Out::Success(binding);
}

RadiaWorldProbeHandles RadiaWorldProbeGpu::Handles(RenderSceneId scene,
                                                   ViewId view) const noexcept {
    RadiaWorldProbeHandles out;
    for (const ViewEntry& entry : views_) {
        if (entry.scene == scene && entry.view == view && entry.placement.Number() != 0) {
            out.cells = entry.cells[entry.current];
            out.previousCells = entry.cells[1 - entry.current];
            out.state = entry.state;
            out.radiance = entry.radiance;
            out.hitDistance = entry.hitDistance;
            out.layout = entry.placement.Layout();
            out.number = entry.placement.Number();
        }
    }

    return out;
}

void RadiaWorldProbeGpu::RemoveScene(RenderSceneId scene, Array<RenderHandle>& retired) noexcept {
    for (usize index = views_.Size(); index-- > 0;) {
        if (views_[index].scene == scene) {
            ReleaseEntry(views_[index], retired);
            (void)views_.TryRemoveAtSwap(index);
        }
    }
}

void RadiaWorldProbeGpu::Release(Array<RenderHandle>& retired) noexcept {
    for (ViewEntry& entry : views_) {
        ReleaseEntry(entry, retired);
    }

    views_.Clear();
}

} // namespace rocks::render
