#include <Renderer/PathTracingGpu.h>

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <Platform/Atomics.h>
#include <RenderBase/ComputeDispatch.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/FullscreenPass.h>
#include <RenderBase/PipelineStatePresets.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/InstanceCullingGpu.h>
#include <Renderer/LightProfileAtlasGpu.h>
#include <Renderer/PathTracingGlassEnergy.h>
#include <Renderer/RadiaHitLightingGpu.h>
#include <Renderer/RectLightAtlasGpu.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/RendererLog.h>
#include <Renderer/SceneGpuFrame.h>
#include <Renderer/SkyLightGpu.h>
#include <Renderer/VolumetricCloud.h>
#include <Renderer/VolumetricCloudGpu.h>
#include <RendererShaders/PathTracingShaderParameters.h>
#include <RendererShaders/PathTracingShaderParameters.shaderparams.h>
#include <RendererShaders/PathTracingShaderTypes.h>
#include <RendererShaders/RaySceneShaderTypes.h>
#include <Shared/RaySceneLayout.h>

#include "EngineComputeDispatch.h"
#include "PostPassHelpers.h"
#include "RadiaLightingPasses.h"
#include "RadiaProbePasses.h"
#include "RadiaTraceBindings.h"

namespace rocks::render {

namespace {

TraceScopeName PathTracingCameraRaysPassName("Renderer.PathTracingCameraRays");
TraceScopeName PathTracingTracePassName("Renderer.PathTracingTrace");
TraceScopeName PathTracingSegmentLightsPassName("Renderer.PathTracingSegmentLights");
TraceScopeName PathTracingShadePassName("Renderer.PathTracingShade");
TraceScopeName PathTracingSubsurfacePassName("Renderer.PathTracingSubsurface");
TraceScopeName PathTracingAccumulatePassName("Renderer.PathTracingAccumulate");
TraceScopeName PathTracingStartTracePassName("Renderer.PathTracingStartMediumTrace");
TraceScopeName PathTracingStartGatherPassName("Renderer.PathTracingStartMediumGather");
TraceScopeName PathTracingSkyTablePassName("Renderer.PathTracingSkyTable");
TraceScopeName PathTracingStatsReducePassName("Renderer.PathTracingStatsReduce");
TraceScopeName PathTracingCompositePassName("Renderer.PathTracingComposite");

// 광선마다 가장 큰 칸이 표면이다. 띠의 줄 수를 그것으로 정한다.
constexpr uint32 PathTracingRayBytes = RaySurfaceBytes + RaySurfacePathBytes + RayDecalRecordBytes;
// 경로와 그 매질, 표면 아래를 걷는 상태다.
constexpr uint32 PathTracingPathBytes =
    RayPathBytes + PathTracingMediumBytes + PathTracingWalkBytes;
static_assert(RayHitRecordBytes <= PathTracingRayBytes && RayHitPlaceBytes <= PathTracingRayBytes &&
              PathTracingPathBytes <= PathTracingRayBytes &&
              PathTracingLightBytes + PathTracingGuideBytes + PathCloudRays * PathCloudRayBytes +
                      PathSegmentBytes + PathHoldoutBytes <=
                  PathTracingRayBytes);

using PathTracingRecorder = radia_probe::Recorder<PathTracingParameters, PathTracingConstants>;

graphics::PipelineBindingNames PathTracingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = "forwardLight_lightData";
    names.bufferViews[1] = RaySceneName;
    names.bufferViews[2] = RayGeometriesName;
    names.bufferViews[3] = RayTrianglesName;
    names.bufferViews[4] = RayHitsName;
    names.bufferViews[5] = RayHitPlacesName;
    names.bufferViews[6] = RaySurfacesName;
    names.bufferViews[7] = RayPathsName;
    names.bufferViews[8] = PathTracingLightsName;
    names.bufferViews[9] = PathTracingStartMediumName;
    names.bufferViews[10] = PathTracingSkyTableName;
    names.bufferViews[11] = PathTracingGlassEnergyName;
    names.bufferViews[12] = PathTracingVolumesName;
    names.writableBuffers[0] = RayHitsOutputName;
    names.writableBuffers[1] = RayHitPlacesOutputName;
    names.writableBuffers[2] = RayPathsOutputName;
    names.writableBuffers[3] = PathTracingLightsOutputName;
    names.writableTextures[4] = PathTracingColorOutputName;
    names.writableTextures[5] = PathTracingBackgroundOutputName;
    names.writableBuffers[6] = PathTracingStartMediumOutputName;
    names.writableBuffers[7] = PathTracingSkyTableOutputName;
    return names;
}

// 추적하는 CS의 이름이다. 이 CS는 광선의 버퍼를 쓰기만 하므로 읽는 자리에 격자를 둔다.
graphics::PipelineBindingNames PathTracingTraceNames() noexcept {
    graphics::PipelineBindingNames names = PathTracingNames();
    names.bufferViews[4] = PathTracingGridTopName;
    names.bufferViews[5] = PathTracingGridIndirectionName;
    names.bufferViews[6] = PathTracingGridDensestName;
    names.bufferViews[8] = PathTracingGridExtinctionName;
    names.bufferViews[9] = PathTracingGridScatteringName;
    names.bufferViews[11] = PathTracingGridEmissionName;
    return names;
}

// 비추는 CS의 이름이다. 그림자 광선이 격자를 지난다.
graphics::PipelineBindingNames PathTracingShadeNames() noexcept {
    graphics::PipelineBindingNames names = PathTracingNames();
    names.bufferViews[9] = PathTracingGridTopName;
    names.bufferViews[13] = PathTracingGridIndirectionName;
    names.bufferViews[14] = PathTracingGridDensestName;
    names.bufferViews[15] = PathTracingGridExtinctionName;
    return names;
}

// 광선 위의 광원을 고르는 CS의 이름이다. 매질의 산란도 격자에서 읽는다.
graphics::PipelineBindingNames PathTracingSegmentNames() noexcept {
    graphics::PipelineBindingNames names = PathTracingShadeNames();
    names.bufferViews[4] = PathTracingGridScatteringName;
    names.bufferViews[5] = PathTracingGridEmissionName;
    return names;
}

// 그림만 쓰는 CS 둘(누적, 통계 줄이기)의 이름이다. 광선의 버퍼를 쓰지 않으므로 그 자리에 통계와
// 안내 그림을 둔다.
graphics::PipelineBindingNames PathTracingImageNames() noexcept {
    graphics::PipelineBindingNames names = PathTracingNames();
    names.writableBuffers[0] = {};
    names.writableBuffers[1] = {};
    names.writableBuffers[2] = {};
    names.writableTextures[0] = PathTracingStatsOutputName;
    names.writableTextures[1] = PathTracingAlbedoOutputName;
    names.writableTextures[2] = PathTracingNormalOutputName;
    return names;
}

// 띠 하나의 광선마다의 것이다. 다음 띠가 다시 쓴다.
struct PathTracingStreams {
    GraphBuffer hits;
    GraphBuffer places;
    GraphBuffer paths;
    GraphBuffer lights;
};

bool SamplesSegmentLights(const PathTracingInputs& inputs) noexcept {
    return PathTracingSamplesSegmentLights(inputs.settings, inputs.volumes,
                                           inputs.lighting->localLightCount);
}

// 광선마다의 빛이 차지하는 byte다. 안내 그림의 값과 구름에 가릴 수 있는 빛의 기록, 볼륨을 지나는
// 구간, holdout이 가린 비율이 차례로 뒤에 붙는다.
uint32 PathTracingLightStride(const PathTracingInputs& inputs) noexcept {
    return PathTracingLightBytes + (inputs.guides ? PathTracingGuideBytes : 0u) +
           (inputs.volumes.clouds ? PathCloudRays * PathCloudRayBytes : 0u) +
           (SamplesSegmentLights(inputs) ? PathSegmentBytes : 0u) +
           (inputs.settings.holdout.active ? PathHoldoutBytes : 0u);
}

Result<PathTracingStreams> CreatePathTracingStreams(RenderGraph& graph, uint64 rays,
                                                    uint32 lightBytes) noexcept {
    struct Request {
        GraphBuffer* target;
        uint32 bytes;
        const char* name;
    };

    PathTracingStreams streams;
    const Request requests[] = {{&streams.hits, RayHitRecordBytes, "PathTracingHits"},
                                {&streams.places, RayHitPlaceBytes, "PathTracingHitPlaces"},
                                {&streams.paths, PathTracingPathBytes, "PathTracingPaths"},
                                {&streams.lights, lightBytes, "PathTracingLights"}};
    for (const Request& request : requests) {
        auto made = radia_lighting::CreateRawBuffer(graph, rays * (request.bytes / sizeof(uint32)),
                                                    request.name);
        if (!made) {
            return Result<PathTracingStreams>::Failure(made.Error());
        }

        *request.target = made.Value();
    }

    return Result<PathTracingStreams>::Success(streams);
}

bool HasPathTracingGrid(const PathTracingVoxelGrid& grid) noexcept {
    return !grid.top.IsNull() && !grid.indirection.IsNull() && !grid.densest.IsNull() &&
           !grid.extinction.IsNull() && !grid.scattering.IsNull() && !grid.emission.IsNull();
}

bool HasPathTracingInputs(const PathTracingInputs& inputs) noexcept {
    const bool stats = inputs.settings.adaptiveErrorThreshold > 0.0f;
    const bool history =
        !inputs.historyColor.IsNull() && !inputs.historyBackground.IsNull() &&
        (!stats || !inputs.historyStats.IsNull()) &&
        (!inputs.guides || (!inputs.historyAlbedo.IsNull() && !inputs.historyNormal.IsNull()));
    return inputs.renderSize.x > 0 && inputs.renderSize.y > 0 && inputs.bindings != nullptr &&
           !inputs.scene.scene.IsNull() && inputs.lighting != nullptr &&
           inputs.lighting->surfaces != nullptr && !inputs.skyCube.IsNull() &&
           (!PathTracingNeedsGlassEnergy(inputs.settings, inputs.scene) ||
            inputs.glassEnergy.Size() == PathGlassEnergyTexels) &&
           (!inputs.volumes.heterogeneous || HasPathTracingGrid(inputs.grid)) &&
           (!inputs.volumes.clouds || (inputs.clouds != nullptr &&
                                       (inputs.sample == 0 || !inputs.historyCloudMap.IsNull()))) &&
           (inputs.sample == 0 || history);
}

// source가 있으면 그것을, 없으면 0만 담은 작은 버퍼를 읽는 view다.
Result<GraphBufferView> ReadOrZeros(RenderGraph& graph, radia_lighting::GraphViews& views,
                                    GraphBuffer source, const char* name) noexcept {
    constexpr uint8 Zeros[PathTracingStartMediumBytes] = {};
    return source.IsNull() ? engine_compute::UploadRawBuffer(graph, Zeros, name)
                           : Result<GraphBufferView>::Success(views.Read(source));
}

// 격자를 묶는다. 격자가 없으면 읽히지 않는 버퍼 하나를 그 자리에 둔다.
Result<void> FillPathTracingGrid(RenderGraph& graph, const PathTracingInputs& inputs,
                                 PathTracingParameters& out) noexcept {
    PathTracingVoxelGrid grid = inputs.grid;
    if (!inputs.volumes.heterogeneous) {
        auto none = UploadUintBuffer(graph, Span<const uint32>(), "PathTracingNoGrid");
        if (!none) {
            return Result<void>::Failure(none.Error());
        }

        const GraphBufferView unused = none.Value();
        grid = PathTracingVoxelGrid{unused, unused, unused, unused, unused, unused};
    }

    out.pathTracingGridTop.view = grid.top;
    out.pathTracingGridIndirection.view = grid.indirection;
    out.pathTracingGridDensest.view = grid.densest;
    out.pathTracingGridExtinction.view = grid.extinction;
    out.pathTracingGridScattering.view = grid.scattering;
    out.pathTracingGridEmission.view = grid.emission;
    return Result<void>::Success();
}

// 표면만 빼고 모두 채운 자원이다. CS마다 제가 쓰는 것만 고르므로 읽는 칸과 쓰는 칸이 같은 버퍼여도
// 된다.
Result<PathTracingParameters*>
MakePathTracingParameters(RenderGraph& graph, const PathTracingInputs& inputs,
                          const PathTracingStreams& streams,
                          const PathTracingTargets& targets) noexcept {
    using Out = Result<PathTracingParameters*>;
    auto* const parameters = graph.AllocateParameters<PathTracingParameters>();
    if (parameters == nullptr) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    const RadiaHitLighting& lighting = *inputs.lighting;
    ForwardLightResources& lights = parameters->forwardLight;
    lights.lightData.view = lighting.lights;
    lights.lightProfileAtlas.texture = lighting.lightProfileAtlas;
    lights.lightProfileAtlas.sampler = SamplerOverride::Of(LightProfileAtlasSampler());
    lights.rectLightAtlas.texture = lighting.rectLightAtlas;
    lights.rectLightAtlas.sampler = SamplerOverride::Of(RectLightAtlasSampler());
    lights.preintegratedGf.texture = lighting.preintegratedGf;
    lights.subsurfaceProfileAtlas.texture = lighting.subsurfaceProfileAtlas;
    lights.specularProfileAtlas.texture = lighting.specularProfileAtlas;
    CloudShadowMapResources& clouds = parameters->cloudShadowMaps;
    clouds.map0.texture = lighting.cloudShadowMaps[0];
    clouds.map0.sampler = SamplerOverride::Of(VolumetricCloudSampler());
    clouds.map1.texture = lighting.cloudShadowMaps[1];
    clouds.map1.sampler = SamplerOverride::Of(VolumetricCloudSampler());
    parameters->radiaSkyCube.texture = inputs.skyCube;
    parameters->radiaSkyCube.sampler = SamplerOverride::Of(SkyLightCubeSampler());
    parameters->rayScene.view = inputs.scene.scene;
    parameters->rayGeometries.view = inputs.scene.geometries;
    parameters->rayTriangles.view = inputs.scene.triangles;

    // 끈 그림은 누적하는 CS가 쓰지 않는다. 그 자리에 작은 텍스처 하나를 묶는다.
    GraphTexture unused;
    if (targets.stats.IsNull() || targets.albedo.IsNull()) {
        auto made = post_pass::CreateTexture(
            graph, IntVec2(1, 1), 1, graphics::PixelFormat::RGBA32Float, "PathTracingNoImage");
        if (!made) {
            return Out::Failure(made.Error());
        }

        unused = made.Value();
    }

    auto stats = post_pass::CreateMipView(graph, targets.stats.IsNull() ? unused : targets.stats, 0,
                                          graphics::ViewAccess::ReadWrite);
    if (!stats) {
        return Out::Failure(stats.Error());
    }

    radia_lighting::GraphViews views(graph);
    parameters->rayHits.view = views.Read(streams.hits);
    parameters->rayHitPlaces.view = views.Read(streams.places);
    parameters->rayPaths.view = views.Read(streams.paths);
    parameters->pathTracingLights.view = views.Read(streams.lights);
    parameters->rayHitsOutput.view = views.Write(streams.hits);
    parameters->rayHitPlacesOutput.view = views.Write(streams.places);
    parameters->rayPathsOutput.view = views.Write(streams.paths);
    parameters->pathTracingLightsOutput.view = views.Write(streams.lights);
    parameters->pathTracingColorOutput.view = views.Write(targets.color);
    parameters->pathTracingBackgroundOutput.view = views.Write(targets.background);
    parameters->pathTracingStatsOutput.view = stats.Value();
    parameters->pathTracingAlbedoOutput.view =
        views.Write(targets.albedo.IsNull() ? unused : targets.albedo);
    parameters->pathTracingNormalOutput.view =
        views.Write(targets.normal.IsNull() ? unused : targets.normal);
    // 0만 담은 매질은 매질이 없는 자리다.
    auto medium = ReadOrZeros(graph, views, targets.medium, "PathTracingNoStartMedium");
    auto skyTable = ReadOrZeros(graph, views, targets.skyTable, "PathTracingNoSkyTable");
    // 유리가 없는 장면의 셰이더는 테이블을 읽지 않는다. 빈 테이블은 0 하나로 올라간다.
    const Span<const uint32> energy = PathTracingNeedsGlassEnergy(inputs.settings, inputs.scene)
                                          ? inputs.glassEnergy
                                          : Span<const uint32>();
    auto glassEnergy = engine_compute::UploadRawBuffer(
        graph,
        Span<const uint8>(reinterpret_cast<const uint8*>(energy.Data()),
                          energy.Size() * sizeof(uint32)),
        "PathTracingGlassEnergy");
    auto volumes = engine_compute::UploadRawBuffer(
        graph,
        Span<const uint8>(reinterpret_cast<const uint8*>(inputs.volumes.rows),
                          sizeof(inputs.volumes.rows)),
        "PathTracingVolumes");
    if (!medium || !skyTable || !glassEnergy || !volumes) {
        return Out::Failure(!medium        ? medium.Error()
                            : !skyTable    ? skyTable.Error()
                            : !glassEnergy ? glassEnergy.Error()
                                           : volumes.Error());
    }

    parameters->pathTracingGlassEnergy.view = glassEnergy.Value();
    parameters->pathTracingVolumes.view = volumes.Value();
    parameters->pathTracingStartMedium.view = medium.Value();
    parameters->pathTracingSkyTable.view = skyTable.Value();
    if (auto filled = FillPathTracingGrid(graph, inputs, *parameters); !filled) {
        return Out::Failure(filled.Error());
    }

    auto made = views.Status();
    return made ? Out::Success(parameters) : Out::Failure(made.Error());
}

// 광선 rays개의 히트(base.rayHits)에서 표면을 구해 묶은 자원이다. 나머지는 base와 같다. 자리와
// 경로가 없는 base(카메라의 매질)의 표면에는 데칼이 없다. seed는 PathTracingClosureSeed다.
Result<const PathTracingParameters*> WithPathTracingSurfaces(const SceneGpuFrame& frame,
                                                             const PathTracingInputs& inputs,
                                                             const PathTracingParameters& base,
                                                             uint32 rays, uint32 seed) noexcept {
    using Out = Result<const PathTracingParameters*>;
    // 경로의 거칠기는 1까지다. 상한이 1이면 언제나 데칼을 본다.
    const float cutoff = inputs.settings.decalRoughnessCutoff;
    RayHitSurfaceRequest request;
    request.hits = base.rayHits.view;
    request.rayCount = rays;
    request.content = RaySurfaceContent::Path;
    request.closureSeed = seed;
    request.places = base.rayHitPlaces.view;
    request.paths = base.rayPaths.view;
    request.decalRoughnessCutoff = cutoff < 1.0f ? cutoff : 2.0f;
    auto surfaces = inputs.lighting->surfaces->AddSurfaces(frame, request);
    auto* const parameters = frame.graph.AllocateParameters<PathTracingParameters>();
    if (!surfaces || parameters == nullptr) {
        return Out::Failure(!surfaces ? surfaces.Error() : ErrorCode::OutOfMemory);
    }

    *parameters = base;
    parameters->raySurfaces.view = surfaces.Value();
    return Out::Success(parameters);
}

// 카메라에서 위로 쏜 광선 하나가 만나는 유리와 물의 면을 차례로 지나며 카메라의 매질을
// 구한다(10.14.4절).
Result<GraphBuffer> AddPathTracingStartMedium(const SceneGpuFrame& frame,
                                              const PathTracingShaders& shaders,
                                              const PathTracingInputs& inputs) noexcept {
    using Out = Result<GraphBuffer>;
    RenderGraph& graph = frame.graph;
    auto medium = radia_lighting::CreateRawBuffer(
        graph, PathTracingStartMediumBytes / sizeof(uint32), "PathTracingStartMedium");
    auto hit = radia_lighting::CreateRawBuffer(graph, RayHitRecordBytes / sizeof(uint32),
                                               "PathTracingStartMediumHit");
    auto* const shared = graph.AllocateParameters<PathTracingParameters>();
    if (!medium || !hit || shared == nullptr) {
        return Out::Failure(!medium ? medium.Error() : !hit ? hit.Error() : ErrorCode::OutOfMemory);
    }

    shared->rayScene.view = inputs.scene.scene;
    shared->rayGeometries.view = inputs.scene.geometries;
    shared->rayTriangles.view = inputs.scene.triangles;
    radia_lighting::GraphViews views(graph);
    shared->rayHits.view = views.Read(hit.Value());
    shared->rayHitsOutput.view = views.Write(hit.Value());
    shared->pathTracingStartMediumOutput.view = views.Write(medium.Value());
    if (auto made = views.Status(); !made) {
        return Out::Failure(made.Error());
    }

    PathTracingConstants constants{};
    constants.pathTracingState.y = 1;
    constants.pathTracingScale.z = PathTracingRayLength;
    const graphics::PipelineBindingNames names = PathTracingNames();
    const ComputeGroupCount groups{1, 1, 1};
    PathTracingRecorder recorder(frame, shared, constants, *inputs.bindings);
    const uint32 layers = inputs.settings.maxTransparentLayers;
    for (uint32 layer = 0; layer < layers; ++layer) {
        constants.pathTracingState.z =
            (layer == 0 ? PathTracingPrimary : 0u) | (layer + 1 == layers ? PathTracingLast : 0u);
        recorder.SetParameters(shared);
        recorder.Add(shaders.startMediumTrace, names, PathTracingStartTracePassName, groups);
        if (auto added = recorder.Status(); !added) {
            return Out::Failure(added.Error());
        }

        auto surfaces =
            WithPathTracingSurfaces(frame, inputs, *shared, 1, PathTracingClosureSeed(0, layer, 0));
        if (!surfaces) {
            return Out::Failure(surfaces.Error());
        }

        recorder.SetParameters(surfaces.Value());
        recorder.Add(shaders.startMediumGather, names, PathTracingStartGatherPassName, groups);
    }

    auto recorded = recorder.Status();
    return recorded ? Out::Success(medium.Value()) : Out::Failure(recorded.Error());
}

// 하늘의 밝기에 비례해 방향을 고르는 테이블을 만든다(11.1.1절). 잎을 재고, 더해 올라가고, 평균을
// 뺀 뒤 다시 더한다.
Result<GraphBuffer> AddPathTracingSkyTable(const SceneGpuFrame& frame,
                                           const PathTracingShaders& shaders,
                                           const PathTracingInputs& inputs,
                                           uint32 levels) noexcept {
    using Out = Result<GraphBuffer>;
    RenderGraph& graph = frame.graph;
    auto table =
        radia_lighting::CreateRawBuffer(graph, PathTracingSkyNodes(levels), "PathTracingSkyTable");
    auto* const parameters = graph.AllocateParameters<PathTracingParameters>();
    if (!table || parameters == nullptr) {
        return Out::Failure(!table ? table.Error() : ErrorCode::OutOfMemory);
    }

    parameters->radiaSkyCube.texture = inputs.skyCube;
    parameters->radiaSkyCube.sampler = SamplerOverride::Of(SkyLightCubeSampler());
    radia_lighting::GraphViews views(graph);
    parameters->pathTracingSkyTableOutput.view = views.Write(table.Value());
    if (auto made = views.Status(); !made) {
        return Out::Failure(made.Error());
    }

    const graphics::PipelineBindingNames names = PathTracingNames();
    PathTracingConstants constants{};
    PathTracingRecorder recorder(frame, parameters, constants, *inputs.bindings);
    const auto add = [&](uint32 task, uint32 level) noexcept {
        constants.pathTracingSky = shader::ShaderUint4{levels, task, level, 0u};
        recorder.Add(shaders.skyTable, names, PathTracingSkyTablePassName,
                     WrapGroupCount(GroupsFor(1u << (2u * level), PathTracingSkyGroupSize)));
    };
    for (const uint32 leaves : {PathTracingSkyMeasure, PathTracingSkyTrim}) {
        add(leaves, levels);
        for (uint32 level = levels; level > 0; --level) {
            add(PathTracingSkyGather, level - 1);
        }
    }

    auto recorded = recorder.Status();
    return recorded ? Out::Success(table.Value()) : Out::Failure(recorded.Error());
}

// 첫 표본이 만들어 뒤의 표본이 이어 쓰는 것이다: 카메라의 매질과 하늘의 테이블.
Result<void> AddPathTracingFirstSample(const SceneGpuFrame& frame,
                                       const PathTracingShaders& shaders,
                                       const PathTracingInputs& inputs,
                                       PathTracingTargets& targets) noexcept {
    if ((inputs.scene.translucents || inputs.scene.waters) &&
        inputs.settings.maxTransparentLayers != 0) {
        auto medium = AddPathTracingStartMedium(frame, shaders, inputs);
        if (!medium) {
            return Result<void>::Failure(medium.Error());
        }

        targets.medium = medium.Value();
    }

    // 대기를 지나는 경로는 하늘을 읽지 않는다(13.1절).
    const bool samplesSky = inputs.settings.skyLightSampling && !inputs.volumes.atmosphere;
    const uint32 levels = samplesSky ? PathTracingSkyLevels(inputs.skyCubeSize) : 0u;
    if (levels != 0) {
        auto table = AddPathTracingSkyTable(frame, shaders, inputs, levels);
        if (!table) {
            return Result<void>::Failure(table.Error());
        }

        targets.skyTable = table.Value();
        targets.skyLevels = levels;
    }

    return Result<void>::Success();
}

// 첫 표본은 이력을 읽지 않고, 끈 그림은 언제나 읽지 않는다. 그 자리에 묶을 텍스처 하나를 둔다.
Result<void> FillPathTracingHistory(RenderGraph& graph, const PathTracingInputs& inputs,
                                    PathTracingParameters& out) noexcept {
    struct Read {
        GraphTexture history;
        GraphTexture* bound;
    };

    const Read reads[] = {{inputs.historyColor, &out.pathTracingHistoryColor.texture},
                          {inputs.historyBackground, &out.pathTracingHistoryBackground.texture},
                          {inputs.historyStats, &out.pathTracingHistoryStats.texture},
                          {inputs.guides ? inputs.historyAlbedo : GraphTexture{},
                           &out.pathTracingHistoryAlbedo.texture},
                          {inputs.guides ? inputs.historyNormal : GraphTexture{},
                           &out.pathTracingHistoryNormal.texture}};
    auto none = post_pass::AddEmptyTexture(graph, 1, graphics::PixelFormat::RGBA32Float,
                                           "PathTracingNoHistory");
    if (!none) {
        return Result<void>::Failure(none.Error());
    }

    for (const Read& read : reads) {
        const bool exists = inputs.sample != 0 && !read.history.IsNull();
        *read.bound = exists ? read.history : none.Value();
    }

    return Result<void>::Success();
}

uint32 PathTracingPartsOf(const PathTracingSettings& settings) noexcept {
    const PostPathTracingParts& parts = settings.parts;
    return (parts.emissive ? PathTracingPartEmissive : 0u) |
           (parts.diffuse ? PathTracingPartDiffuse : 0u) |
           (parts.specular ? PathTracingPartSpecular : 0u) |
           (parts.volume ? PathTracingPartVolume : 0u) |
           (parts.indirectDiffuse ? PathTracingPartIndirectDiffuse : 0u) |
           (parts.indirectSpecular ? PathTracingPartIndirectSpecular : 0u) |
           (parts.indirectVolume ? PathTracingPartIndirectVolume : 0u) |
           (settings.emissiveMaterials ? PathTracingPartBouncedEmissive : 0u);
}

uint32 PathTracingVolumeFlagsOf(const PathTracingInputs& inputs) noexcept {
    return (inputs.volumes.fog ? PathTracingFog : 0u) |
           (inputs.volumes.atmosphere ? PathTracingAtmosphere : 0u) |
           (inputs.volumes.heterogeneous ? PathTracingHeterogeneous : 0u) |
           (inputs.volumes.clouds ? PathTracingClouds : 0u) |
           (inputs.settings.analyticTransmittance ? PathTracingAnalyticTransmittance : 0u) |
           (SamplesSegmentLights(inputs) ? PathTracingSegments : 0u) |
           (inputs.settings.atmosphereGround ? PathTracingShowsGround : 0u);
}

uint32 PathTracingHoldoutFlagsOf(const PathTracingHoldoutSettings& holdout) noexcept {
    return (holdout.active ? PathTracingHoldout : 0u) | (holdout.fog ? PathTracingHoldsFog : 0u) |
           (holdout.atmosphere ? PathTracingHoldsAtmosphere : 0u) |
           (holdout.heterogeneous ? PathTracingHoldsHeterogeneous : 0u) |
           (holdout.clouds ? PathTracingHoldsClouds : 0u);
}

uint32 PathTracingFlagsOf(const PathTracingInputs& inputs, uint32 trace, uint32 count) noexcept {
    return (trace == 0 ? PathTracingPrimary : 0u) | (trace + 1 == count ? PathTracingLast : 0u) |
           (inputs.settings.approximateCaustics ? PathTracingRoughens : 0u) |
           (inputs.sample != 0 ? PathTracingBlendsHistory : 0u) |
           (inputs.settings.adaptiveErrorThreshold > 0.0f ? PathTracingAdaptive : 0u) |
           (inputs.guides ? PathTracingGuides : 0u) |
           (inputs.settings.energyConservation ? PathTracingConservesEnergy : 0u) |
           PathTracingHoldoutFlagsOf(inputs.settings.holdout) | PathTracingVolumeFlagsOf(inputs) |
           PathTracingPartsOf(inputs.settings);
}

// 구름 머티리얼의 CS는 root 상수를 MeshDraw로 쓴다. 볼륨을 걷는 데 읽는 값만 옮긴다.
PathTracingCloudConstants
PathTracingCloudConstantsOf(const PathTracingConstants& constants,
                            const PathTracingSettings& settings) noexcept {
    PathTracingCloudConstants cloud{};
    cloud.pathTracingCloudControl = constants.pathTracingControl;
    cloud.pathTracingCloudState = constants.pathTracingState;
    cloud.pathTracingCloudScale = constants.pathTracingScale;
    cloud.pathTracingCloudSky = constants.pathTracingSky;
    cloud.pathTracingCloudAdaptive = constants.pathTracingAdaptive;
    // 옥타브의 상한이 머티리얼의 것보다 커도 된다. 1이면 첫 산란만 한다.
    cloud.pathTracingCloudMapping =
        shader::ShaderUint4{math::Max(settings.cloudMapSamples, 1u),
                            settings.cloudOctaves ? VolumetricCloudMaxOctaveCount : 1u, 0u, 0u};
    return cloud;
}

// 구름 맵을 잰다(13.9절). 누적을 시작할 때 한 번이다.
Result<GraphBuffer> AddPathTracingCloudMap(const SceneGpuFrame& frame,
                                           const PathTracingInputs& inputs,
                                           const PathTracingParameters& shared) noexcept {
    using Out = Result<GraphBuffer>;
    const uint64 bytes = PathTracingCloudMapBytes(inputs.settings.cloudMapResolution);
    auto map =
        radia_lighting::CreateRawBuffer(frame.graph, bytes / sizeof(uint32), "PathTracingCloudMap");
    if (!map) {
        return map;
    }

    radia_lighting::GraphViews views(frame.graph);
    PathTracingCloudRequest request;
    request.pass = PathTracingCloudPass::Map;
    request.constants = PathTracingCloudConstantsOf(PathTracingConstants{}, inputs.settings);
    request.parameters = &shared;
    request.cloudMap = views.Write(map.Value());
    request.groups =
        WrapGroupCount(GroupsFor(static_cast<uint32>(bytes / PathCloudMapBytes), RayHitGroupSize));
    if (auto made = views.Status(); !made) {
        return Out::Failure(made.Error());
    }

    auto added = inputs.clouds->AddPass(frame, request);
    return added ? Out::Success(map.Value()) : Out::Failure(added.Error());
}

// 띠 하나의 표본을 구해 이력에 섞는다(10.3절). shared는 표면이 빈 자원이다.
Result<void> AddPathTracingBand(const SceneGpuFrame& frame, const PathTracingShaders& shaders,
                                const PathTracingInputs& inputs,
                                const PathTracingParameters& shared,
                                const PathTracingTargets& targets, uint32 firstRow,
                                uint32 rows) noexcept {
    const uint32 width = static_cast<uint32>(inputs.renderSize.x);
    const uint32 rays = width * rows;
    const PathTracingSettings& settings = inputs.settings;
    const uint32 traces =
        PathTracingTraceCount(settings, inputs.scene.translucents, inputs.scene.subsurfaces);
    const bool walks = PathTracingWalksBelowSurfaces(settings, inputs.scene.subsurfaces);
    PathTracingConstants constants{};
    constants.pathTracingControl = shader::ShaderUint4{width, firstRow, inputs.sample, 0u};
    constants.pathTracingState =
        shader::ShaderUint4{inputs.lighting->lightCount, rays,
                            PathTracingFlagsOf(inputs, 0, traces), settings.maxBounces};
    constants.pathTracingScale =
        shader::ShaderFloat4{settings.filterWidth, settings.maxPathIntensity, PathTracingRayLength,
                             1.0f / (static_cast<float>(inputs.sample) + 1.0f)};
    constants.pathTracingSky =
        shader::ShaderUint4{targets.skyLevels, 0u, 0u, math::Max(settings.maxVolumeSteps, 1u)};
    const PathTracingLens& lens = settings.lens;
    constants.pathTracingLens = shader::ShaderFloat4{lens.radius[0], lens.radius[1],
                                                     lens.focusDistance, lens.petzvalBoxRadius};
    constants.pathTracingPetzval =
        shader::ShaderFloat4{lens.petzvalStrength, lens.petzvalFalloff, lens.petzvalBoxExtents[0],
                             lens.petzvalBoxExtents[1]};
    constants.pathTracingAdaptive =
        shader::ShaderFloat4{settings.adaptiveErrorThreshold,
                             walks ? static_cast<float>(settings.maxSubsurfaceBounces) : 0.0f,
                             settings.subsurfaceGuidingRatio, inputs.skyVolumetricScattering};

    const graphics::PipelineBindingNames names = PathTracingNames();
    const graphics::PipelineBindingNames traceNames = PathTracingTraceNames();
    const graphics::PipelineBindingNames segmentNames = PathTracingSegmentNames();
    const graphics::PipelineBindingNames shadeNames = PathTracingShadeNames();
    const bool segments = SamplesSegmentLights(inputs);
    const ComputeGroupCount groups = WrapGroupCount(GroupsFor(rays, RayHitGroupSize));
    PathTracingCloudRequest clouds;
    clouds.parameters = &shared;
    clouds.groups = groups;
    if (inputs.volumes.clouds) {
        radia_lighting::GraphViews views(frame.graph);
        clouds.cloudMap = views.Read(targets.cloudMap);
        if (auto made = views.Status(); !made) {
            return made;
        }
    }

    // 구름을 보는 경로의 볼륨과 그림자는 구름 머티리얼의 CS가 걷는다(13.9절).
    const auto addClouds = [&](PathTracingCloudPass pass) noexcept {
        if (!inputs.volumes.clouds) {
            return Result<void>::Success();
        }

        clouds.pass = pass;
        clouds.constants = PathTracingCloudConstantsOf(constants, settings);
        return inputs.clouds->AddPass(frame, clouds);
    };
    PathTracingRecorder recorder(frame, &shared, constants, *inputs.bindings);
    recorder.Add(shaders.cameraRays, names, PathTracingCameraRaysPassName, groups);
    for (uint32 trace = 0; trace < traces; ++trace) {
        constants.pathTracingControl.w = trace;
        constants.pathTracingState.z = PathTracingFlagsOf(inputs, trace, traces);
        recorder.SetParameters(&shared);
        recorder.Add(shaders.trace, traceNames, PathTracingTracePassName, groups);
        if (segments) {
            recorder.Add(shaders.segmentLights, segmentNames, PathTracingSegmentLightsPassName,
                         groups);
        }

        if (auto walked = addClouds(PathTracingCloudPass::Walk); !walked) {
            return walked;
        }

        // 카메라 광선에는 걷는 경로가 없다.
        if (walks && trace != 0) {
            recorder.Add(shaders.subsurface, names, PathTracingSubsurfacePassName, groups);
        }

        if (auto added = recorder.Status(); !added) {
            return added;
        }

        auto surfaces = WithPathTracingSurfaces(
            frame, inputs, shared, rays, PathTracingClosureSeed(inputs.sample, trace, firstRow));
        if (!surfaces) {
            return Result<void>::Failure(surfaces.Error());
        }

        recorder.SetParameters(surfaces.Value());
        recorder.Add(shaders.shade, shadeNames, PathTracingShadePassName, groups);
        if (auto shadowed = addClouds(PathTracingCloudPass::Shadow); !shadowed) {
            return shadowed;
        }
    }

    recorder.SetParameters(&shared);
    recorder.Add(shaders.accumulate, PathTracingImageNames(), PathTracingAccumulatePassName,
                 groups);
    return recorder.Status();
}

// 이번 표본까지의 통계의 거친 mip을 만든다. 다음 표본이 읽는다(11.4절).
Result<void> AddPathTracingStatsMips(const SceneGpuFrame& frame, const PathTracingShaders& shaders,
                                     const PathTracingInputs& inputs, GraphTexture stats) noexcept {
    RenderGraph& graph = frame.graph;
    const graphics::PipelineBindingNames names = PathTracingImageNames();
    const uint32 mips = PathTracingStatsMips(inputs.renderSize);
    PathTracingConstants constants{};
    PathTracingRecorder recorder(frame, nullptr, constants, *inputs.bindings);
    uint32 width = static_cast<uint32>(inputs.renderSize.x);
    uint32 height = static_cast<uint32>(inputs.renderSize.y);
    for (uint32 mip = 1; mip < mips; ++mip) {
        auto* const parameters = graph.AllocateParameters<PathTracingParameters>();
        auto source = post_pass::CreateMipView(graph, stats, mip - 1, graphics::ViewAccess::Read);
        auto target = post_pass::CreateMipView(graph, stats, mip, graphics::ViewAccess::ReadWrite);
        if (parameters == nullptr || !source || !target) {
            return Result<void>::Failure(!source   ? source.Error()
                                         : !target ? target.Error()
                                                   : ErrorCode::OutOfMemory);
        }

        parameters->pathTracingStatsSource.view = source.Value();
        parameters->pathTracingStatsOutput.view = target.Value();
        const uint32 nextWidth = math::Max(width / 2, 1u);
        const uint32 nextHeight = math::Max(height / 2, 1u);
        constants.pathTracingControl = shader::ShaderUint4{width, height, nextWidth, nextHeight};
        recorder.SetParameters(parameters);
        recorder.Add(shaders.statsReduce, names, PathTracingStatsReducePassName,
                     ComputeGroupCount{GroupsFor(nextWidth, PathTracingStatsGroupSide),
                                       GroupsFor(nextHeight, PathTracingStatsGroupSide), 1});
        width = nextWidth;
        height = nextHeight;
    }

    return recorder.Status();
}

// 이번 표본까지의 그림을 담을 텍스처들이다.
Result<void> CreatePathTracingImages(RenderGraph& graph, const PathTracingInputs& inputs,
                                     PathTracingTargets& targets) noexcept {
    struct Request {
        GraphTexture* target;
        bool wanted;
        uint32 mips;
        const char* name;
    };

    const bool adaptive = inputs.settings.adaptiveErrorThreshold > 0.0f;
    const Request requests[] = {
        {&targets.color, true, 1, "PathTracingColor"},
        {&targets.background, true, 1, "PathTracingBackground"},
        {&targets.stats, adaptive, PathTracingStatsMips(inputs.renderSize), "PathTracingStats"},
        {&targets.albedo, inputs.guides, 1, "PathTracingAlbedo"},
        {&targets.normal, inputs.guides, 1, "PathTracingNormal"}};
    for (const Request& request : requests) {
        if (!request.wanted) {
            continue;
        }

        auto made = post_pass::CreateTexture(graph, inputs.renderSize, request.mips,
                                             graphics::PixelFormat::RGBA32Float, request.name);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        *request.target = made.Value();
    }

    return Result<void>::Success();
}

// pass가 값으로 잡는 기록이다.
struct PathTracingCompositeRecord {
    SharedConstantBindings bindings;
    SharedConstantSlotMap slotMap;
    const ShaderResourceMap* resourceMap = nullptr;
    const PathTracingCompositeParameters* parameters = nullptr;
    graphics::PipelineHandle pipeline;
    IntVec2 origin;
    IntVec2 size;
    uint32* failures = nullptr;
};

void ExecutePathTracingComposite(GraphPassContext& pass,
                                 const PathTracingCompositeRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    commands.SetPipeline(record.pipeline);
    commands.SetViewport(post_pass::RectViewport(record.origin, record.size));
    commands.SetScissor(post_pass::RectScissor(record.origin, record.size));
    if (!record.bindings.Apply(commands, record.slotMap) ||
        !pass.SetParameters(*record.resourceMap, record.parameters)) {
        if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
            Log::Error(LogRenderer, "Path tracing could not bind its constants or resources; the "
                                    "traced image is not drawn");
        }

        return;
    }

    DrawFullscreenTriangle(commands);
}

// 색 + 배경의 투과(둘째 출력) × 장면 색이고, 알파는 holdout이 가린 비율에 덮고 남은 장면
// 알파를 더한다. 깊이는 늘 쓴다.
Result<graphics::PipelineHandle>
FindPathTracingCompositePipeline(const SceneGpuFrame& frame, const PathTracingShaders& shaders,
                                 graphics::PixelFormat depthFormat) noexcept {
    using Out = Result<graphics::PipelineHandle>;
    auto request =
        FullscreenPipelineRequest(frame.shaders, shaders.composite.entry, RendererSceneColorFormat);
    if (!request) {
        return Out::Failure(request.Error());
    }

    GraphicsPipelineRequest pipeline = request.Value();
    pipeline.vertexEntry = shaders.vertexEntry;
    graphics::ColorTargetBlend blend;
    blend.enable = true;
    blend.sourceColor = graphics::BlendFactor::One;
    blend.destinationColor = graphics::BlendFactor::Source1Color;
    blend.sourceAlpha = graphics::BlendFactor::One;
    blend.destinationAlpha = graphics::BlendFactor::Source1Alpha;
    blend.writeMask = graphics::ColorWriteMask::All;
    SetBlend(pipeline.state, blend);
    pipeline.state.depthFormat = depthFormat;
    pipeline.state.depthStencil.depthTest = true;
    pipeline.state.depthStencil.depthWrite = true;
    pipeline.state.depthStencil.depthCompare = graphics::CompareFunction::Always;
    auto handle = frame.cache.FindOrCreate(pipeline);
    if (!handle) {
        Log::Error(LogRenderer, "The path tracing composite pipeline could not be created: {Error}",
                   ErrorCodeName(handle.Error()));
    }

    return handle;
}

} // namespace

Result<void> OpenPathTracing(Allocator& allocator, ShaderSet& shaders,
                             const SharedConstantSlotTable& slots,
                             PathTracingShaders& out) noexcept {
    struct Request {
        const shader::ShaderTypeName& type;
        RadiaProbeShaderPass& target;
        const graphics::PipelineBindingNames& names;
    };

    PathTracingShaders opened;
    const graphics::PipelineBindingNames names = PathTracingNames();
    // 자원 지도의 이름은 그 CS를 기록할 때의 이름과 같아야 한다. 다르면 버퍼가 다른 자리로 간다.
    const graphics::PipelineBindingNames traceNames = PathTracingTraceNames();
    const graphics::PipelineBindingNames segmentNames = PathTracingSegmentNames();
    const graphics::PipelineBindingNames shadeNames = PathTracingShadeNames();
    const graphics::PipelineBindingNames imageNames = PathTracingImageNames();
    const Request requests[] = {
        {PathTracingCameraRaysComputeType, opened.cameraRays, names},
        {PathTracingTraceComputeType, opened.trace, traceNames},
        {PathTracingSegmentLightsComputeType, opened.segmentLights, segmentNames},
        {PathTracingShadeComputeType, opened.shade, shadeNames},
        {PathTracingSubsurfaceComputeType, opened.subsurface, names},
        {PathTracingAccumulateComputeType, opened.accumulate, imageNames},
        {PathTracingStartMediumTraceComputeType, opened.startMediumTrace, names},
        {PathTracingStartMediumGatherComputeType, opened.startMediumGather, names},
        {PathTracingSkyTableComputeType, opened.skyTable, names},
        {PathTracingStatsReduceComputeType, opened.statsReduce, imageNames}};
    for (const Request& request : requests) {
        auto made = radia_trace::OpenRayPass<PathTracingParameters>(
            allocator, shaders, slots, request.type, 0, request.names, request.target);
        if (!made) {
            return made;
        }

        if (request.target.shader.map == nullptr) {
            return Result<void>::Success();
        }
    }

    auto vertex = shaders.FindEntry(FullscreenTriangleVertexType.hash, shader::NoVertexInputType);
    auto pixel = shaders.FindEntry(PathTracingCompositePixelType.hash, shader::NoVertexInputType);
    if (!vertex || !pixel) {
        return radia_trace::IgnoreMissingRayPass(
            Result<void>::Failure(!vertex ? vertex.Error() : pixel.Error()));
    }

    opened.vertexEntry = vertex.Value();
    auto composite = OpenFullscreenPixelShader(
        allocator, shaders, slots, opened.vertexEntry, pixel.Value(),
        shader::ShaderParameterLayoutOf<PathTracingCompositeParameters>(),
        graphics::PipelineBindingNames{}, "path tracing composite", opened.composite);
    if (!composite) {
        return composite;
    }

    out = Move(opened);
    return Result<void>::Success();
}

bool PathTracingWalksBelowSurfaces(const PathTracingSettings& settings, bool subsurfaces) noexcept {
    return subsurfaces && settings.maxSubsurfaceBounces != 0 && settings.maxBounces != 0;
}

bool PathTracingNeedsGlassEnergy(const PathTracingSettings& settings,
                                 const RaySceneBinding& scene) noexcept {
    return settings.energyConservation && (scene.translucents || scene.waters);
}

bool PathTracingSamplesSegmentLights(const PathTracingSettings& settings,
                                     const PathTracingVolumes& volumes,
                                     uint32 localLights) noexcept {
    return settings.volumeLightSampling && localLights != 0 &&
           (volumes.fog || volumes.atmosphere || volumes.heterogeneous || volumes.clouds);
}

uint32 PathTracingTraceCount(const PathTracingSettings& settings, bool translucents,
                             bool subsurfaces) noexcept {
    return settings.maxBounces + 1 + (translucents ? settings.maxTransparentLayers : 0u) +
           (PathTracingWalksBelowSurfaces(settings, subsurfaces) ? 1u : 0u);
}

uint32 PathTracingSkyLevels(uint32 cubeSize) noexcept {
    if (cubeSize == 0) {
        return 0;
    }

    uint32 levels = 1;
    while (levels < PathTracingMaxSkyLevels && (1u << (levels - 1)) < cubeSize) {
        ++levels;
    }

    return levels;
}

uint32 PathTracingSkyNodes(uint32 levels) noexcept {
    return ((1u << (2u * (levels + 1))) - 1u) / 3u;
}

uint32 PathTracingStatsMips(IntVec2 renderSize) noexcept {
    uint32 mips = 1;
    int32 side = math::Min(renderSize.x, renderSize.y) / 2;
    while (mips < PathTracingMaxStatsMips && side > 0) {
        ++mips;
        side /= 2;
    }

    return mips;
}

uint32 PathTracingBandRows(IntVec2 renderSize, uint64 bufferBytes) noexcept {
    if (renderSize.x <= 0 || renderSize.y <= 0) {
        return 0;
    }

    const uint64 width = static_cast<uint64>(renderSize.x);
    const uint64 rays =
        math::Min(bufferBytes / PathTracingRayBytes, uint64{NumericLimits<uint32>::Max()});
    return static_cast<uint32>(math::Min(rays / width, static_cast<uint64>(renderSize.y)));
}

uint64 PathTracingCloudMapBytes(uint32 cells) noexcept {
    return uint64{cells} * cells * PathCloudMapBytes;
}

uint32 PathTracingClosureSeed(uint32 sample, uint32 trace, uint32 firstRow) noexcept {
    const uint64 mixed = HashCombine(HashCombine(sample, trace), firstRow);
    return static_cast<uint32>(MixHash(mixed)) | 1u;
}

Result<PathTracingTargets> AddPathTracingPasses(const SceneGpuFrame& frame,
                                                const PathTracingShaders& shaders,
                                                const PathTracingInputs& inputs) noexcept {
    using Out = Result<PathTracingTargets>;
    const uint32 bandRows =
        PathTracingBandRows(inputs.renderSize, frame.device.Caps().limits.storageBufferBytes);
    if (!shaders.IsOpen() || !HasPathTracingInputs(inputs) || bandRows == 0) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    RenderGraph& graph = frame.graph;
    PathTracingTargets targets;
    if (auto created = CreatePathTracingImages(graph, inputs, targets); !created) {
        return Out::Failure(created.Error());
    }

    if (inputs.sample == 0) {
        if (auto made = AddPathTracingFirstSample(frame, shaders, inputs, targets); !made) {
            return Out::Failure(made.Error());
        }
    } else {
        targets.medium = inputs.historyMedium;
        targets.skyTable = inputs.historySkyTable;
        targets.skyLevels = inputs.historySkyLevels;
        targets.cloudMap = inputs.volumes.clouds ? inputs.historyCloudMap : GraphBuffer{};
    }

    const uint32 rows = static_cast<uint32>(inputs.renderSize.y);
    auto streams = CreatePathTracingStreams(
        graph, static_cast<uint64>(inputs.renderSize.x) * static_cast<uint64>(bandRows),
        PathTracingLightStride(inputs));
    if (!streams) {
        return Out::Failure(streams.Error());
    }

    auto shared = MakePathTracingParameters(graph, inputs, streams.Value(), targets);
    if (!shared) {
        return Out::Failure(shared.Error());
    }

    if (auto filled = FillPathTracingHistory(graph, inputs, *shared.Value()); !filled) {
        return Out::Failure(filled.Error());
    }

    if (inputs.volumes.clouds && targets.cloudMap.IsNull()) {
        auto map = AddPathTracingCloudMap(frame, inputs, *shared.Value());
        if (!map) {
            return Out::Failure(map.Error());
        }

        targets.cloudMap = map.Value();
    }

    for (uint32 first = 0; first < rows; first += bandRows) {
        auto added = AddPathTracingBand(frame, shaders, inputs, *shared.Value(), targets, first,
                                        math::Min(bandRows, rows - first));
        if (!added) {
            return Out::Failure(added.Error());
        }
    }

    if (!targets.stats.IsNull()) {
        if (auto added = AddPathTracingStatsMips(frame, shaders, inputs, targets.stats); !added) {
            return Out::Failure(added.Error());
        }
    }

    return Out::Success(targets);
}

Result<GraphTexture> AddPathTracingDenoise(const SceneGpuFrame& frame,
                                           PathTracingDenoiser& denoiser,
                                           const PathTracingTargets& traced,
                                           IntVec2 renderSize) noexcept {
    if (traced.color.IsNull() || traced.albedo.IsNull() || traced.normal.IsNull()) {
        return Result<GraphTexture>::Failure(ErrorCode::InvalidArgument);
    }

    auto output = post_pass::CreateTexture(
        frame.graph, renderSize, 1, graphics::PixelFormat::RGBA32Float, "PathTracingDenoised");
    if (!output) {
        return output;
    }

    PathTracingDenoiserInputs inputs;
    inputs.color = traced.color;
    inputs.albedo = traced.albedo;
    inputs.normal = traced.normal;
    inputs.output = output.Value();
    inputs.size = renderSize;
    auto added = denoiser.AddPasses(frame, inputs);
    return added ? Move(output) : Result<GraphTexture>::Failure(added.Error());
}

Result<void> AddPathTracingCompositePass(const SceneGpuFrame& frame,
                                         const PathTracingShaders& shaders,
                                         const PathTracingCompositeInputs& inputs) noexcept {
    if (!shaders.IsOpen() || inputs.bindings == nullptr || inputs.traced.color.IsNull() ||
        inputs.traced.background.IsNull() || inputs.aerialPerspective.IsNull() ||
        inputs.sceneColor.IsNull() || inputs.sceneDepth.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    RenderGraph& graph = frame.graph;
    auto pipeline = FindPathTracingCompositePipeline(frame, shaders, inputs.depthFormat);
    if (!pipeline) {
        return Result<void>::Failure(pipeline.Error());
    }

    auto* const parameters = graph.AllocateParameters<PathTracingCompositeParameters>();
    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (parameters == nullptr || !failures) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const GraphTexture radiance = inputs.denoised.IsNull() ? inputs.traced.color : inputs.denoised;
    parameters->pathTracingColor.texture = inputs.traced.color;
    parameters->pathTracingRadiance.texture = radiance;
    parameters->pathTracingBackground.texture = inputs.traced.background;
    parameters->aerialPerspectiveVolume.texture = inputs.aerialPerspective;

    GraphColorTarget color;
    color.texture = inputs.sceneColor;
    color.load = GraphLoadAction::Load;
    GraphDepthTarget depth;
    depth.texture = inputs.sceneDepth;
    depth.depthLoad = GraphLoadAction::Load;
    depth.stencilLoad = GraphLoadAction::Load;
    GraphPassAccesses accesses(graph);
    accesses.ColorTarget(color)
        .DepthTarget(depth)
        .Texture(inputs.traced.color, graphics::ResourceAccess::SrvGraphics)
        .Texture(radiance, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.traced.background, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.aerialPerspective, graphics::ResourceAccess::SrvGraphics);

    const PathTracingCompositeRecord record{
        *inputs.bindings,  shaders.composite.slotMap, shaders.composite.resourceMap.Get(),
        parameters,        pipeline.Value(),          inputs.viewRectMin,
        inputs.renderSize, failures.Value()};
    auto added = graph.AddPass(
        PathTracingCompositePassName, GraphPassKind::Raster, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept { ExecutePathTracingComposite(pass, record); });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

} // namespace rocks::render
