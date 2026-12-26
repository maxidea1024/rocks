#include "RadiaHitLightingPasses.h"

#include <Base/NumericLimits.h>
#include <Graphics/Device.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/InstanceCullingGpu.h>
#include <Renderer/LightProfileAtlasGpu.h>
#include <Renderer/RadiaHitLightingGpu.h>
#include <Renderer/RadiaSceneQuality.h>
#include <Renderer/RectLightAtlasGpu.h>
#include <Renderer/VolumetricCloudGpu.h>
#include <RendererShaders/RadiaLightingShaderParameters.h>
#include <RendererShaders/RadiaLightingShaderParameters.shaderparams.h>
#include <RendererShaders/RaySceneShaderTypes.h>
#include <Shared/RaySceneLayout.h>

#include "EngineComputeDispatch.h"

namespace rocks::render {

namespace {

TraceScopeName RadiaRayHitLightingPassName("Renderer.RadiaRayHitLighting");

static_assert(static_cast<uint32>(RadiaHitShadows::None) == RayHitShadowsNone &&
              static_cast<uint32>(RadiaHitShadows::Center) == RayHitShadowsCenter &&
              static_cast<uint32>(RadiaHitShadows::Area) == RayHitShadowsArea);
// 광선마다 가장 큰 칸이다. 표면도 이 크기를 넘지 않는다.
static_assert(RaySurfaceBytes <= RayHitRecordBytes && RayHitPlaceBytes <= RayHitRecordBytes &&
              RayHitLightBytes <= RayHitRecordBytes);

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
    names.writableBuffers[0] = RayHitLightsOutputName;
    return names;
}

} // namespace

Result<void> OpenRadiaHitLighting(Allocator& allocator, ShaderSet& shaders,
                                  const SharedConstantSlotTable& slots,
                                  RadiaProbeShaderPass& out) noexcept {
    return radia_trace::OpenRayPass<RadiaRayHitLightingParameters>(
        allocator, shaders, slots, RadiaRayHitLightingComputeType, 0, RayHitLightingNames(), out);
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

bool ShadesHits(const SceneGpuFrame& frame, const RadiaProbeInputs& inputs,
                const RadiaRayTracePasses& passes, bool wanted, uint64 rays) noexcept {
    const RadiaHitLighting* const lighting = inputs.hitLighting;
    if (!wanted || lighting == nullptr || lighting->surfaces == nullptr ||
        lighting->pass == nullptr || lighting->pass->shader.map == nullptr ||
        passes.record.shader.map == nullptr || passes.resolve.shader.map == nullptr) {
        return false;
    }

    if (rays > NumericLimits<uint32>::Max() ||
        rays * RayHitRecordBytes > frame.device.Caps().limits.storageBufferBytes) {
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

Result<void> AddHitLighting(const SceneGpuFrame& frame, const RadiaProbeInputs& inputs,
                            const HitStreams& streams, uint64 rays,
                            const RayHitGroups& groups) noexcept {
    const RadiaHitLighting& lighting = *inputs.hitLighting;
    radia_lighting::GraphViews views(frame.graph);
    const GraphBufferView hits = views.Read(streams.hits);
    if (auto made = views.Status(); !made) {
        return made;
    }

    auto surfaces = lighting.surfaces->AddSurfaces(frame, hits, static_cast<uint32>(rays), groups);
    auto* const parameters = frame.graph.AllocateParameters<RadiaRayHitLightingParameters>();
    if (!surfaces || parameters == nullptr) {
        return Result<void>::Failure(!surfaces ? surfaces.Error() : ErrorCode::OutOfMemory);
    }

    parameters->forwardLight.lightData.view = lighting.lights;
    parameters->forwardLight.lightProfileAtlas.texture = lighting.lightProfileAtlas;
    parameters->forwardLight.lightProfileAtlas.sampler =
        SamplerOverride::Of(LightProfileAtlasSampler());
    parameters->forwardLight.rectLightAtlas.texture = lighting.rectLightAtlas;
    parameters->forwardLight.rectLightAtlas.sampler = SamplerOverride::Of(RectLightAtlasSampler());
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
    if (auto made = views.Status(); !made) {
        return made;
    }

    RadiaRayHitLightingConstants constants{};
    constants.hitLightingControl = shader::ShaderUint4{
        lighting.lightCount, static_cast<uint32>(inputs.settings.rayTracing.hitShadows),
        inputs.surface.size, 0u};
    constants.hitLightingScale = shader::ShaderFloat4{
        1.0f / RadiaCachedPreExposureOf(inputs.settings), 1.0f / RadiaColorBoostOf(inputs.quality),
        RadiaMaxTraceDistanceOf(inputs.settings, inputs.quality), 0.0f};
    radia_probe::Recorder<RadiaRayHitLightingParameters, RadiaRayHitLightingConstants> recorder(
        frame, parameters, constants, *inputs.bindings);
    recorder.Add(*lighting.pass, RayHitLightingNames(), RadiaRayHitLightingPassName,
                 ComputeGroupCount{}, engine_compute::IndirectGroups{groups.buffer, groups.offset});
    return recorder.Status();
}

} // namespace radia_trace

} // namespace rocks::render
