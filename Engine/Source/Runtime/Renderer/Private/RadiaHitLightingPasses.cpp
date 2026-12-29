#include "RadiaHitLightingPasses.h"

#include <Base/NumericLimits.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/InstanceCullingGpu.h>
#include <Renderer/LightProfileAtlasGpu.h>
#include <Renderer/RadiaHitLightingGpu.h>
#include <Renderer/RadiaSceneQuality.h>
#include <Renderer/RectLightAtlasGpu.h>
#include <Renderer/SkyLightGpu.h>
#include <Renderer/VolumetricCloudGpu.h>
#include <RendererShaders/RadiaLightingShaderParameters.h>
#include <RendererShaders/RadiaLightingShaderParameters.shaderparams.h>
#include <RenderBase/ComputeDispatch.h>
#include <RendererShaders/RaySceneShaderTypes.h>
#include <Shared/RaySceneLayout.h>

#include "EngineComputeDispatch.h"

namespace rocks::render {

namespace {

TraceScopeName RadiaRayHitLightingPassName("Renderer.RadiaRayHitLighting");
TraceScopeName RadiaRayBounceTracePassName("Renderer.RadiaRayBounceTrace");

static_assert(static_cast<uint32>(RadiaHitShadows::None) == RayHitShadowsNone &&
              static_cast<uint32>(RadiaHitShadows::Center) == RayHitShadowsCenter &&
              static_cast<uint32>(RadiaHitShadows::Area) == RayHitShadowsArea);
// 광선마다 가장 큰 칸이다. 표면도 이 크기를 넘지 않는다.
static_assert(RaySurfaceBytes <= RayHitRecordBytes && RayHitPlaceBytes <= RayHitRecordBytes &&
              RayHitLightBytes <= RayHitRecordBytes && RayPathBytes <= RayHitRecordBytes);

// 비추는 CS와 튕긴 광선을 쏘는 CS가 함께 쓴다. CS마다 자기가 쓰는 것만 고른다.
graphics::PipelineBindingNames RayHitLightingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = "forwardLight_lightData";
    names.bufferViews[1] = RaySceneName;
    names.bufferViews[2] = RayGeometriesName;
    names.bufferViews[3] = RayTrianglesName;
    names.bufferViews[4] = RayHitsName;
    names.bufferViews[5] = RayHitPlacesName;
    names.bufferViews[6] = RaySurfacesName;
    names.bufferViews[7] = RadiaCardsName;
    names.bufferViews[8] = RadiaMeshCardsName;
    names.bufferViews[9] = RadiaPagesName;
    names.bufferViews[10] = RadiaCardPagesName;
    names.bufferViews[11] = RadiaInstancesName;
    names.bufferViews[12] = RayPathsName;
    names.writableBuffers[0] = RayHitLightsOutputName;
    names.writableBuffers[1] = RayPathsOutputName;
    names.writableBuffers[2] = RayHitsOutputName;
    names.writableBuffers[3] = RayHitPlacesOutputName;
    return names;
}

} // namespace

Result<void> OpenRadiaHitLighting(Allocator& allocator, ShaderSet& shaders,
                                  const SharedConstantSlotTable& slots,
                                  RadiaHitLightingShaders& out) noexcept {
    struct Request {
        const shader::ShaderTypeName& type;
        uint32 permutation;
        RadiaProbeShaderPass& target;
    };

    RadiaHitLightingShaders opened;
    const Request requests[] = {{RadiaRayHitLightingComputeType, 0, opened.lighting},
                                {RadiaRayHitLightingComputeType, 1, opened.paths},
                                {RadiaRayBounceTraceComputeType, 0, opened.bounce}};
    for (const Request& request : requests) {
        auto made = radia_trace::OpenRayPass<RadiaRayHitLightingParameters>(
            allocator, shaders, slots, request.type, request.permutation, RayHitLightingNames(),
            request.target);
        if (!made) {
            return made;
        }
    }

    out = Move(opened);
    return Result<void>::Success();
}

Result<void> UploadRadiaHitLights(RenderGraph& graph, const RadiaLights& lights,
                                  RadiaHitLighting& out) noexcept {
    const shader::ShaderFloat4 none[1] = {};
    auto data = UploadFloat4Buffer(
        graph, lights.data.IsEmpty() ? Span<const shader::ShaderFloat4>(none) : lights.data.View(),
        "RadiaRayHitLights");
    if (!data) {
        return Result<void>::Failure(data.Error());
    }

    out.lights = data.Value();
    out.lightCount = lights.count;
    out.localLightCount = static_cast<uint32>(lights.local.Size());
    return Result<void>::Success();
}

namespace radia_trace {

graphics::PipelineBindingNames RecordNames(const graphics::PipelineBindingNames& trace) noexcept {
    graphics::PipelineBindingNames names;
    for (usize index = 0; index < graphics::MaxPipelineNamedSlots; ++index) {
        names.bufferViews[index] = trace.bufferViews[index];
    }

    names.writableBuffers[0] = RayHitsOutputName;
    names.writableBuffers[1] = RayHitPlacesOutputName;
    return names;
}

bool FitsHitStreams(const SceneGpuFrame& frame, uint64 rays) noexcept {
    return rays <= NumericLimits<uint32>::Max() &&
           rays * RayHitRecordBytes <= frame.device.Caps().limits.storageBufferBytes;
}

bool ShadesHits(const SceneGpuFrame& frame, const RadiaProbeInputs& inputs,
                const RadiaRayTracePasses& passes, bool wanted, uint64 rays) noexcept {
    const RadiaHitLighting* const lighting = inputs.hitLighting;
    if (!wanted || lighting == nullptr || lighting->surfaces == nullptr ||
        lighting->shaders == nullptr || !lighting->shaders->IsOpen() ||
        passes.record.shader.map == nullptr || passes.resolve.shader.map == nullptr) {
        return false;
    }

    if (!FitsHitStreams(frame, rays)) {
        lighting->surfaces->ReportTooManyRays(rays);
        return false;
    }

    return true;
}

Result<HitStreams> CreateHitStreams(RenderGraph& graph, uint64 rays) noexcept {
    struct Request {
        GraphBuffer* target;
        uint32 bytes;
        const char* name;
    };

    HitStreams streams;
    const Request requests[] = {{&streams.hits, RayHitRecordBytes, "RadiaRayHits"},
                                {&streams.places, RayHitPlaceBytes, "RadiaRayHitPlaces"},
                                {&streams.lights, RayHitLightBytes, "RadiaRayHitLighting"}};
    for (const Request& request : requests) {
        auto made = radia_lighting::CreateRawBuffer(graph, rays * (request.bytes / sizeof(uint32)),
                                                    request.name);
        if (!made) {
            return Result<HitStreams>::Failure(made.Error());
        }

        *request.target = made.Value();
    }

    return Result<HitStreams>::Success(streams);
}

namespace {

// 여러 번 튕기는 광선이 단계 사이에 두는 것이다. hits와 places는 두 번째 히트부터 되풀이해 쓴다.
struct PathStreams {
    GraphBuffer paths;
    GraphBuffer hits;
    GraphBuffer places;
};

Result<PathStreams> CreatePathStreams(RenderGraph& graph, uint64 rays) noexcept {
    struct Request {
        GraphBuffer* target;
        uint32 bytes;
        const char* name;
    };

    PathStreams streams;
    const Request requests[] = {{&streams.paths, RayPathBytes, "RadiaRayPaths"},
                                {&streams.hits, RayHitRecordBytes, "RadiaRayBounceHits"},
                                {&streams.places, RayHitPlaceBytes, "RadiaRayBouncePlaces"}};
    for (const Request& request : requests) {
        auto made = radia_lighting::CreateRawBuffer(graph, rays * (request.bytes / sizeof(uint32)),
                                                    request.name);
        if (!made) {
            return Result<PathStreams>::Failure(made.Error());
        }

        *request.target = made.Value();
    }

    return Result<PathStreams>::Success(streams);
}

// 히트의 표면을 구하고, 비추는 CS와 다음 광선을 쏘는 CS가 함께 쓰는 자원을 채운다. next는 여러 번
// 튕기지 않으면 null이다.
Result<RadiaRayHitLightingParameters*>
MakeHitLightingParameters(const SceneGpuFrame& frame, const RadiaProbeInputs& inputs,
                          const HitStreams& streams, const PathStreams* next, uint64 rays,
                          const RayHitGroups& groups) noexcept {
    using Out = Result<RadiaRayHitLightingParameters*>;
    const RadiaHitLighting& lighting = *inputs.hitLighting;
    radia_lighting::GraphViews views(frame.graph);
    const GraphBufferView hits = views.Read(streams.hits);
    if (auto made = views.Status(); !made) {
        return Out::Failure(made.Error());
    }

    RayHitSurfaceRequest request;
    request.hits = hits;
    request.rayCount = static_cast<uint32>(rays);
    request.groups = groups;
    auto surfaces = lighting.surfaces->AddSurfaces(frame, request);
    auto* const parameters = frame.graph.AllocateParameters<RadiaRayHitLightingParameters>();
    if (!surfaces || parameters == nullptr) {
        return Out::Failure(!surfaces ? surfaces.Error() : ErrorCode::OutOfMemory);
    }

    parameters->forwardLight.lightData.view = lighting.lights;
    parameters->forwardLight.lightProfileAtlas.texture = lighting.lightProfileAtlas;
    parameters->forwardLight.lightProfileAtlas.sampler =
        SamplerOverride::Of(LightProfileAtlasSampler());
    parameters->forwardLight.rectLightAtlas.texture = lighting.rectLightAtlas;
    parameters->forwardLight.rectLightAtlas.sampler = SamplerOverride::Of(RectLightAtlasSampler());
    parameters->forwardLight.skyIrradiance.texture = lighting.skyIrradiance;
    parameters->cloudShadowMaps.map0.texture = lighting.cloudShadowMaps[0];
    parameters->cloudShadowMaps.map0.sampler = SamplerOverride::Of(VolumetricCloudSampler());
    parameters->cloudShadowMaps.map1.texture = lighting.cloudShadowMaps[1];
    parameters->cloudShadowMaps.map1.sampler = SamplerOverride::Of(VolumetricCloudSampler());
    FillRaySceneBinding(inputs.rayScene, *parameters);
    parameters->rayHits.view = hits;
    parameters->rayHitPlaces.view = views.Read(streams.places);
    parameters->raySurfaces.view = surfaces.Value();
    parameters->radiaCards.view = inputs.scene.cards;
    parameters->radiaMeshCards.view = inputs.scene.meshCards;
    parameters->radiaPages.view = inputs.scene.pages;
    parameters->radiaCardPages.view = inputs.scene.cardPages;
    parameters->radiaInstances.view = inputs.scene.instances;
    parameters->radiaSurfaceDepth.texture = inputs.surface.depth;
    parameters->radiaSurfaceDepth.sampler = radia_lighting::TexelSampler();
    parameters->radiaSurfaceValues.texture = inputs.lighting.indirect;
    parameters->radiaSurfaceValues.sampler = radia_lighting::TexelSampler();
    parameters->rayHitLightsOutput.view = views.Write(streams.lights);
    if (next != nullptr) {
        parameters->forwardLight.preintegratedGf.texture = lighting.preintegratedGf;
        parameters->radiaSurfaceFinal.texture = inputs.lighting.final;
        parameters->radiaSurfaceFinal.sampler = radia_lighting::TexelSampler();
        parameters->radiaSkyCube.texture = inputs.skyCube;
        parameters->radiaSkyCube.sampler = SamplerOverride::Of(SkyLightCubeSampler());
        parameters->rayPaths.view = views.Read(next->paths);
        parameters->rayPathsOutput.view = views.Write(next->paths);
        parameters->rayHitsOutput.view = views.Write(next->hits);
        parameters->rayHitPlacesOutput.view = views.Write(next->places);
    }

    auto made = views.Status();
    return made ? Out::Success(parameters) : Out::Failure(made.Error());
}

RadiaRayHitLightingConstants MakeHitLightingConstants(const RadiaProbeInputs& inputs,
                                                      const HitPathSettings& paths) noexcept {
    RadiaRayHitLightingConstants constants{};
    constants.hitLightingControl = shader::ShaderUint4{
        inputs.hitLighting->lightCount, static_cast<uint32>(inputs.settings.rayTracing.hitShadows),
        inputs.surface.size, inputs.hitLighting->skyLit ? RayHitSkyLit : 0u};
    constants.hitLightingScale = shader::ShaderFloat4{
        1.0f / RadiaCachedPreExposureOf(inputs.settings), 1.0f / RadiaColorBoostOf(inputs.quality),
        RadiaMaxTraceDistanceOf(inputs.settings, inputs.quality), inputs.rayScene.radius};
    constants.hitLightingBounce = shader::ShaderFloat4{
        paths.maxRoughness, 1.0f / paths.roughnessFade, 1.0f - paths.samplingBias, 0.0f};
    return constants;
}

using HitLightingRecorder =
    radia_probe::Recorder<RadiaRayHitLightingParameters, RadiaRayHitLightingConstants>;

// 첫 히트부터 차례로 비추고 다음 광선을 쏜다(8.4.7절). 마지막 히트는 비추기만 한다.
Result<void> AddHitPaths(const SceneGpuFrame& frame, const RadiaProbeInputs& inputs,
                         const HitStreams& streams, uint64 rays, const RayHitGroups& groups,
                         const HitPathSettings& paths) noexcept {
    auto next = CreatePathStreams(frame.graph, rays);
    if (!next) {
        return Result<void>::Failure(next.Error());
    }

    const RadiaHitLightingShaders& shaders = *inputs.hitLighting->shaders;
    const graphics::PipelineBindingNames names = RayHitLightingNames();
    const engine_compute::IndirectGroups indirect{groups.buffer, groups.offset};
    RadiaRayHitLightingConstants constants = MakeHitLightingConstants(inputs, paths);
    const uint32 skyLit = constants.hitLightingControl.w;
    HitStreams current = streams;
    for (uint32 bounce = 0; bounce < paths.bounces; ++bounce) {
        const bool continues = bounce + 1 < paths.bounces;
        auto parameters =
            MakeHitLightingParameters(frame, inputs, current, &next.Value(), rays, groups);
        if (!parameters) {
            return Result<void>::Failure(parameters.Error());
        }

        constants.hitLightingControl.w =
            skyLit | (bounce == 0 ? RayPathFirst : 0u) | (continues ? RayPathContinues : 0u);
        HitLightingRecorder recorder(frame, parameters.Value(), constants, *inputs.bindings);
        recorder.Add(shaders.paths, names, RadiaRayHitLightingPassName, ComputeGroupCount{},
                     indirect);
        if (continues) {
            recorder.Add(shaders.bounce, names, RadiaRayBounceTracePassName, ComputeGroupCount{},
                         indirect);
        }

        if (auto added = recorder.Status(); !added) {
            return added;
        }

        current.hits = next.Value().hits;
        current.places = next.Value().places;
    }

    return Result<void>::Success();
}

// 확산 경로를 쏘는 CS의 자원이다. 히트를 target에 적고, 빗나간 광선의 하늘을 target.lights에
// 더한다.
Result<RadiaRayHitLightingParameters*>
MakeDiffuseTraceParameters(const SceneGpuFrame& frame, const RadiaProbeInputs& inputs,
                           GraphBuffer paths, const HitStreams& target) noexcept {
    using Out = Result<RadiaRayHitLightingParameters*>;
    auto* const parameters = frame.graph.AllocateParameters<RadiaRayHitLightingParameters>();
    if (parameters == nullptr) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    radia_lighting::GraphViews views(frame.graph);
    FillRaySceneBinding(inputs.rayScene, *parameters);
    parameters->radiaSkyCube.texture = inputs.skyCube;
    parameters->radiaSkyCube.sampler = SamplerOverride::Of(SkyLightCubeSampler());
    parameters->rayPaths.view = views.Read(paths);
    parameters->rayHitsOutput.view = views.Write(target.hits);
    parameters->rayHitPlacesOutput.view = views.Write(target.places);
    parameters->rayHitLightsOutput.view = views.Write(target.lights);
    auto made = views.Status();
    return made ? Out::Success(parameters) : Out::Failure(made.Error());
}

} // namespace

Result<void> AddDiffusePaths(const SceneGpuFrame& frame, const RadiaProbeInputs& inputs,
                             const HitStreams& streams,
                             const DiffusePathRequest& request) noexcept {
    // 첫 히트는 표본이 되므로 남기고, 나머지는 되풀이해 덮어쓴다.
    PathStreams next;
    next.paths = request.paths;
    if (request.bounces > 0) {
        const uint64 hitWords = request.rays * (RayHitRecordBytes / sizeof(uint32));
        const uint64 placeWords = request.rays * (RayHitPlaceBytes / sizeof(uint32));
        auto hits = radia_lighting::CreateRawBuffer(frame.graph, hitWords, "RadiaRayBounceHits");
        auto places =
            radia_lighting::CreateRawBuffer(frame.graph, placeWords, "RadiaRayBouncePlaces");
        if (!hits || !places) {
            return Result<void>::Failure(!hits ? hits.Error() : places.Error());
        }

        next.hits = hits.Value();
        next.places = places.Value();
    }

    const RadiaHitLightingShaders& shaders = *inputs.hitLighting->shaders;
    const graphics::PipelineBindingNames names = RayHitLightingNames();
    const ComputeGroupCount groups =
        WrapGroupCount(GroupsFor(static_cast<uint32>(request.rays), RayHitGroupSize));
    RadiaRayHitLightingConstants constants = MakeHitLightingConstants(inputs, HitPathSettings{});
    constants.hitLightingBounce.w = request.begin;
    HitStreams current = streams;
    for (uint32 bounce = 0; bounce <= request.bounces; ++bounce) {
        const bool last = bounce == request.bounces;
        auto traced = MakeDiffuseTraceParameters(frame, inputs, request.paths, current);
        if (!traced) {
            return Result<void>::Failure(traced.Error());
        }

        constants.hitLightingControl.w =
            RayPathDiffuse | (bounce == 0 ? RayPathPrimary : 0u) | (last ? RayPathSkyOnly : 0u);
        HitLightingRecorder recorder(frame, traced.Value(), constants, *inputs.bindings);
        recorder.Add(shaders.bounce, names, RadiaRayBounceTracePassName, groups);
        if (!last) {
            auto lit = MakeHitLightingParameters(frame, inputs, current, &next, request.rays,
                                                 RayHitGroups{});
            if (!lit) {
                return Result<void>::Failure(lit.Error());
            }

            constants.hitLightingControl.w = RayPathDiffuse;
            recorder.SetParameters(lit.Value());
            recorder.Add(shaders.paths, names, RadiaRayHitLightingPassName, groups);
        }

        if (auto added = recorder.Status(); !added) {
            return added;
        }

        current.hits = next.hits;
        current.places = next.places;
    }

    return Result<void>::Success();
}

Result<void> AddHitLighting(const SceneGpuFrame& frame, const RadiaProbeInputs& inputs,
                            const HitStreams& streams, uint64 rays, const RayHitGroups& groups,
                            const HitPathSettings& paths) noexcept {
    if (paths.bounces > 1) {
        return AddHitPaths(frame, inputs, streams, rays, groups, paths);
    }

    auto parameters = MakeHitLightingParameters(frame, inputs, streams, nullptr, rays, groups);
    if (!parameters) {
        return Result<void>::Failure(parameters.Error());
    }

    const RadiaRayHitLightingConstants constants = MakeHitLightingConstants(inputs, paths);
    HitLightingRecorder recorder(frame, parameters.Value(), constants, *inputs.bindings);
    recorder.Add(inputs.hitLighting->shaders->lighting, RayHitLightingNames(),
                 RadiaRayHitLightingPassName, ComputeGroupCount{},
                 engine_compute::IndirectGroups{groups.buffer, groups.offset});
    return recorder.Status();
}

} // namespace radia_trace

} // namespace rocks::render
