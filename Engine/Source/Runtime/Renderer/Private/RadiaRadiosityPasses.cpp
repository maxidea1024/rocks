#include "RadiaRadiosityPasses.h"

#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/RadiaRadiosityLayout.h>
#include <Renderer/SkyLightGpu.h>
#include <RendererShaders/RadiaLightingShaderParameters.h>
#include <RendererShaders/RadiaLightingShaderParameters.shaderparams.h>
#include <RendererShaders/RadiaShaderTypes.h>
#include <RendererShaders/RaySceneShaderTypes.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <Shared/RadiaLightingLayout.h>

#include "DistanceFieldBindings.h"
#include "EngineComputeDispatch.h"
#include "RadiaRayBindings.h"

namespace rocks::render::radia_lighting {

namespace {

TraceScopeName RadiosityTilesPassName("Renderer.RadiaRadiosityTiles");
TraceScopeName RadiosityTracePassName("Renderer.RadiaRadiosityTrace");
TraceScopeName RadiosityRayTracePassName("Renderer.RadiaRadiosityRayTrace");
TraceScopeName RadiosityFilterPassName("Renderer.RadiaRadiosityFilter");
TraceScopeName RadiosityProbesPassName("Renderer.RadiaRadiosityProbes");
TraceScopeName RadiosityIntegratePassName("Renderer.RadiaRadiosityIntegrate");

// 필터가 읽는 이웃 수다(RadiaRadiosityFilter.rsf의 표).
constexpr uint32 RadiositySmallKernel = 4;
constexpr uint32 RadiosityLargeKernel = 13;

// 한 프레임의 자원이다.
struct RadiosityBuffers {
    GraphBuffer state;
    GraphBuffer tiles;
    // view마다 maxTiles칸씩, 추적할 타일의 번호다.
    GraphBuffer viewTiles;
    // 타일마다 묶음 하나, 타일마다 광선 묶음 수, probe마다 thread 하나, view마다 광선 묶음 수다.
    GraphBuffer tileArguments;
    GraphBuffer blockArguments;
    GraphBuffer probeArguments;
    GraphBuffer viewArguments;
    // 갱신하는 타일만 담는 텍스처다.
    GraphTexture filtered;
    GraphTexture update;
};

Result<GraphTexture> CreateTileTexture(RenderGraph& graph, uint32 side, const char* name) noexcept {
    graphics::TextureDesc desc;
    desc.width = side;
    desc.height = side;
    desc.format = graphics::PixelFormat::RG11B10Ufloat;
    desc.usage = graphics::TextureUsage::Storage;
    return graph.CreateTexture(desc, name);
}

Result<void> CreateRadiosityBuffers(RenderGraph& graph, const Targets& targets, uint32 viewCount,
                                    RadiosityBuffers& out) noexcept {
    struct Request {
        GraphBuffer* target;
        uint64 uints;
        const char* name;
        bool indirect;
    };

    const uint64 maxTiles = uint64{targets.indirectSide} * targets.indirectSide;
    constexpr uint64 ArgumentsUints = RadiaLightingArgumentsBytes / sizeof(uint32);
    const Request requests[] = {
        {&out.state, RadiaLightingStateUints, "RadiosityState", false},
        {&out.tiles, maxTiles, "RadiosityTiles", false},
        {&out.viewTiles, viewCount * maxTiles, "RadiosityViewTiles", false},
        {&out.tileArguments, ArgumentsUints, "RadiosityTileArguments", true},
        {&out.blockArguments, ArgumentsUints, "RadiosityBlockArguments", true},
        {&out.probeArguments, ArgumentsUints, "RadiosityProbeArguments", true},
        {&out.viewArguments, viewCount * ArgumentsUints, "RadiosityViewArguments", true}};
    for (const Request& request : requests) {
        auto made = CreateRawBuffer(graph, request.uints, request.name, request.indirect);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        *request.target = made.Value();
    }

    auto filtered = CreateTileTexture(graph, targets.indirectSide * targets.radiosity.BlockSide(),
                                      "RadiosityFilteredRays");
    auto update = CreateTileTexture(graph, targets.indirectSide * RadiaLightingTileSize,
                                    "RadiaIndirectUpdate");
    if (!filtered || !update) {
        return Result<void>::Failure(!filtered ? filtered.Error() : update.Error());
    }

    out.filtered = filtered.Value();
    out.update = update.Value();
    return Result<void>::Success();
}

// CS들이 함께 쓰는 자원이다. CS마다 자원 지도가 자기가 쓰는 것만 고른다.
Result<RadiaRadiosityParameters*>
FillRadiosityParameters(const SceneGpuFrame& frame, const RadiaLightingInputs& inputs,
                        const Targets& targets, const RadiosityBuffers& buffers,
                        GraphBufferView viewTable, uint32 viewIndex) noexcept {
    using Out = Result<RadiaRadiosityParameters*>;
    auto* parameters = frame.graph.AllocateParameters<RadiaRadiosityParameters>();
    if (parameters == nullptr) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    const GlobalDistanceFieldBinding& field = inputs.views[viewIndex].field;
    GraphViews views(frame.graph);
    parameters->radiaCards.view = inputs.scene.cards;
    parameters->radiaMeshCards.view = inputs.scene.meshCards;
    parameters->radiaPages.view = inputs.scene.pages;
    parameters->radiaCardPages.view = inputs.scene.cardPages;
    parameters->radiaInstances.view = inputs.scene.instances;
    parameters->radiaLightingViews.view = viewTable;
    parameters->radiaTileList.view = views.Read(buffers.tiles);
    parameters->radiaPageUpdateList.view = views.Read(targets.pageUpdates);
    parameters->radiosityCounts.view = views.Read(buffers.state);
    parameters->radiosityViewTileList.view = views.Read(buffers.viewTiles);
    parameters->radiaSurfaceDepth.texture = inputs.surface.depth;
    parameters->radiaSurfaceDepth.sampler = TexelSampler();
    parameters->radiaSurfaceValues.texture = targets.final;
    parameters->radiaSurfaceValues.sampler = TexelSampler();
    parameters->radiaSurfaceNormal.view = views.Read(inputs.surface.normal);
    FillGlobalDistanceFieldBinding(field, *parameters);
    parameters->globalDistanceFieldPageObjects.view = field.pageObjects;
    radia_trace::FillRaySceneBinding(inputs.views[viewIndex].rays, *parameters);
    parameters->radiaSkyCube.texture = inputs.skyCube;
    parameters->radiaSkyCube.sampler = SamplerOverride::Of(SkyLightCubeSampler());
    parameters->radiosityRays.view = views.Read(targets.rays);
    parameters->radiosityFiltered.view = views.Read(buffers.filtered);
    parameters->radiosityRed.view = views.Read(targets.probes[0]);
    parameters->radiosityGreen.view = views.Read(targets.probes[1]);
    parameters->radiosityBlue.view = views.Read(targets.probes[2]);
    parameters->radiaIndirectLighting.view = views.Read(targets.indirect);
    parameters->radiosityState.view = views.Write(buffers.state);
    parameters->radiosityViewTiles.view = views.Write(buffers.viewTiles);
    parameters->radiosityRaysTarget.view = views.Write(targets.rays);
    parameters->radiosityFilteredTarget.view = views.Write(buffers.filtered);
    parameters->radiosityRedTarget.view = views.Write(targets.probes[0]);
    parameters->radiosityGreenTarget.view = views.Write(targets.probes[1]);
    parameters->radiosityBlueTarget.view = views.Write(targets.probes[2]);
    parameters->radiaIndirectUpdateTarget.view = views.Write(buffers.update);
    auto made = views.Status();
    return made ? Out::Success(parameters) : Out::Failure(made.Error());
}

uint32 RadiosityNeighborCount(uint32 kernel) noexcept {
    if (kernel == 0) {
        return 0;
    }

    return kernel == 1 ? RadiositySmallKernel : RadiosityLargeKernel;
}

RadiaRadiosityConstants RadiosityConstants(const RadiaLightingInputs& inputs,
                                           const Targets& targets) noexcept {
    const RadiaRadiositySettings& settings = inputs.settings.radiosity;
    const RadiaRadiosityLayout& layout = targets.radiosity;
    RadiaRadiosityConstants constants{};
    constants.radiosityControl =
        shader::ShaderUint4{static_cast<uint32>(inputs.views.Size()), 0u,
                            targets.indirectSide * targets.indirectSide, targets.indirectSide};
    constants.radiosityLayout = shader::ShaderUint4{layout.spacingShift, layout.resolution,
                                                    layout.ProbesPerTileSide(), layout.BlockSide()};
    constants.radiosityOptions = shader::ShaderUint4{
        math::Max(settings.maxFrames, 1u),
        settings.fixedJitter < 0 ? 0u : static_cast<uint32>(settings.fixedJitter) + 1u,
        RadiosityNeighborCount(settings.filterKernel), settings.planeWeighting ? 1u : 0u};
    constants.radiosityTrace =
        shader::ShaderFloat4{settings.surfaceBias, settings.minTraceDistance,
                             inputs.quality.maxTraceDistance, settings.maxRayIntensity};
    constants.radiosityScale = shader::ShaderFloat4{
        RadiaCachedPreExposureOf(inputs.settings), static_cast<float>(targets.atlasSize),
        settings.planeWeightingScale, settings.temporal ? 1.0f : 0.0f};
    constants.radiosityHistory = shader::ShaderUint4{targets.radiosityFirstFrame, 0u, 0u, 0u};
    return constants;
}

// 광선 추적은 상수의 일부를 다르게 쓴다(Radia/RadiaRadiosityRayTrace.rsf).
RadiaRadiosityConstants RadiosityRayConstants(const RadiaLightingInputs& inputs, usize viewIndex,
                                              const RadiaRadiosityConstants& traced) noexcept {
    const RadiaRayTracingSettings& settings = inputs.settings.rayTracing;
    RadiaRadiosityConstants constants = traced;
    constants.radiosityTrace.x = settings.bias;
    constants.radiosityHistory.y = platform::BitCast<uint32>(settings.normalBias);
    constants.radiosityHistory.z = platform::BitCast<uint32>(inputs.views[viewIndex].rays.radius);
    return constants;
}

// view마다의 광선이다.
Result<void> AddRadiosityTracePasses(const SceneGpuFrame& frame,
                                     const RadiaLightingShaders& shaders,
                                     const RadiaLightingInputs& inputs, const Targets& targets,
                                     const RadiosityBuffers& buffers, GraphBufferView viewTable,
                                     const RadiaRadiosityConstants& shared) noexcept {
    const RadiaRayTracingSettings& settings = inputs.settings.rayTracing;
    for (uint32 index = 0; index < inputs.views.Size(); ++index) {
        auto parameters =
            FillRadiosityParameters(frame, inputs, targets, buffers, viewTable, index);
        if (!parameters) {
            return Result<void>::Failure(parameters.Error());
        }

        const bool rays = radia_trace::TracesRays(settings, inputs.views[index].rays,
                                                  shaders.radiosityRayTrace, settings.radiosity);
        const PostShaderPass& pass = rays ? shaders.radiosityRayTrace : shaders.radiosityTrace;
        RadiaRadiosityConstants constants =
            rays ? RadiosityRayConstants(inputs, index, shared) : shared;
        constants.radiosityControl.y = index;
        const engine_compute::IndirectGroups groups{buffers.viewArguments,
                                                    uint64{index} * RadiaLightingArgumentsBytes +
                                                        RadiaLightingArgumentsPerElement};
        if (auto added = engine_compute::AddSharedDispatch(
                frame.graph, frame.cache, frame.shaders, pass.entry, *pass.map, RadiosityNames(),
                parameters.Value(), constants, *inputs.bindings,
                rays ? shaders.radiosityRayTraceSlots : shaders.radiosityTraceSlots,
                ComputeGroupCount{}, rays ? RadiosityRayTracePassName : RadiosityTracePassName,
                groups);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

graphics::PipelineBindingNames RadiosityNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = RadiaCardsName;
    names.bufferViews[1] = RadiaMeshCardsName;
    names.bufferViews[2] = RadiaPagesName;
    names.bufferViews[3] = RadiaCardPagesName;
    names.bufferViews[4] = RadiaInstancesName;
    names.bufferViews[5] = RadiaLightingViewsName;
    names.bufferViews[6] = RadiaTileListName;
    names.bufferViews[7] = RadiaPageUpdateListName;
    names.bufferViews[8] = RadiosityCountsName;
    names.bufferViews[9] = RadiosityViewTileListName;
    names.bufferViews[10] = GlobalDistanceFieldClipmapsName;
    names.bufferViews[11] = GlobalDistanceFieldPageTableName;
    names.bufferViews[12] = GlobalDistanceFieldPageObjectsName;
    names.bufferViews[13] = RaySceneName;
    names.bufferViews[14] = RayGeometriesName;
    names.bufferViews[15] = RayTrianglesName;
    names.writableBuffers[0] = RadiosityStateName;
    names.writableBuffers[1] = RadiosityViewTilesName;
    names.writableTextures[2] = RadiosityRaysTargetName;
    names.writableTextures[3] = RadiosityFilteredTargetName;
    names.writableTextures[4] = RadiosityRedTargetName;
    names.writableTextures[5] = RadiosityGreenTargetName;
    names.writableTextures[6] = RadiosityBlueTargetName;
    names.writableTextures[7] = RadiaIndirectUpdateTargetName;
    return names;
}

Result<void> AddRadiosityPasses(const SceneGpuFrame& frame, const RadiaLightingShaders& shaders,
                                const RadiaLightingInputs& inputs, const Targets& targets,
                                GraphBufferView viewTable) noexcept {
    const uint32 viewCount = static_cast<uint32>(inputs.views.Size());
    const RadiaRadiosityLayout& layout = targets.radiosity;
    RadiosityBuffers buffers;
    if (auto created = CreateRadiosityBuffers(frame.graph, targets, viewCount, buffers); !created) {
        return created;
    }

    SelectRequest select;
    select.state = buffers.state;
    select.tiles = buffers.tiles;
    select.viewTable = viewTable;
    select.budget = targets.indirectSide * targets.indirectSide;
    select.updateColumn = RadiaPageIndirectFrame;
    select.historyLimit = RadiosityHistoryLimit(inputs.settings.radiosity);
    Result<void> added = AddSelectPasses(frame, shaders, inputs, targets, select);
    const auto addArguments = [&](GraphBuffer target, uint32 firstState, uint32 count,
                                  uint32 multiplier) noexcept {
        if (added) {
            ArgumentsRequest request;
            request.counts = buffers.state;
            request.target = target;
            request.firstState = firstState;
            request.count = count;
            request.multiplier = multiplier;
            added = AddArgumentsPass(frame, shaders, request);
        }
    };
    const uint32 probesPerTile = layout.ProbesPerTileSide() * layout.ProbesPerTileSide();
    addArguments(buffers.tileArguments, RadiaLightingStateTiles, 1, 1);
    addArguments(buffers.blockArguments, RadiaLightingStateTiles, 1, layout.GroupsPerTile());
    addArguments(buffers.probeArguments, RadiaLightingStateTiles, 1, probesPerTile);

    auto parameters = FillRadiosityParameters(frame, inputs, targets, buffers, viewTable, 0);
    if (!parameters) {
        return Result<void>::Failure(parameters.Error());
    }

    const RadiaRadiosityConstants constants = RadiosityConstants(inputs, targets);
    const auto dispatch = [&](const PostShaderPass& pass, GraphBuffer arguments, uint64 offset,
                              TraceScopeName& name) noexcept {
        if (added) {
            added = engine_compute::AddDispatch(
                frame.graph, frame.cache, frame.shaders, pass.entry, *pass.map, RadiosityNames(),
                parameters.Value(), constants, GraphTextureView{}, ComputeGroupCount{}, name,
                engine_compute::IndirectGroups{arguments, offset});
        }
    };
    dispatch(shaders.radiosityTiles, buffers.tileArguments, 0, RadiosityTilesPassName);
    addArguments(buffers.viewArguments, RadiaLightingStateLightTiles, viewCount,
                 layout.GroupsPerTile());
    if (added) {
        added =
            AddRadiosityTracePasses(frame, shaders, inputs, targets, buffers, viewTable, constants);
    }

    dispatch(shaders.radiosityFilter, buffers.blockArguments, RadiaLightingArgumentsPerElement,
             RadiosityFilterPassName);
    dispatch(shaders.radiosityProbes, buffers.probeArguments, 0, RadiosityProbesPassName);
    dispatch(shaders.radiosityIntegrate, buffers.tileArguments, RadiaLightingArgumentsPerElement,
             RadiosityIntegratePassName);
    if (!added) {
        return added;
    }

    CombineRequest combine;
    combine.state = buffers.state;
    combine.tiles = buffers.tiles;
    combine.tileArguments = buffers.tileArguments;
    combine.indirectUpdate = buffers.update;
    combine.updateSide = targets.indirectSide;
    return AddCombinePass(frame, shaders, inputs, targets, combine);
}

} // namespace rocks::render::radia_lighting
