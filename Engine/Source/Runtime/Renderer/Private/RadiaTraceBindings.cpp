#include "RadiaTraceBindings.h"

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/InstanceCullingGpu.h>
#include <Renderer/RadiaSceneQuality.h>
#include <Renderer/SceneGpuFrame.h>
#include <Renderer/SkyLightGpu.h>
#include <RendererShaders/RadiaProbeShaderParameters.shaderparams.h>
#include <RendererShaders/RadiaShaderTypes.h>
#include <RendererShaders/RaySceneShaderTypes.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <Shared/RadiaProbeLayout.h>
#include <Shared/RadiaWorldProbeLayout.h>

#include "DistanceFieldBindings.h"
#include "EngineComputeDispatch.h"
#include "PostPassHelpers.h"
#include "RadiaHitLightingPasses.h"

namespace rocks::render::radia_trace {

namespace {

// 광선의 시작을 표면에서 띄우는 거리(cm)다(UE r.Lumen.DiffuseIndirect.SurfaceBias).
constexpr float RadiaProbeSurfaceBias = 5.0f;
// 카메라에서 이 거리(cm)부터 객체마다의 거리장을 쓰지 않는다(UE
// r.Lumen.DiffuseIndirect.CardTraceEndDistanceFromCamera).
constexpr float RadiaProbeMeshTraceEnd = 4000.0f;
// 막힌 광선에 하늘을 다 더하는 거리의 가장 작은 값(cm)이다.
constexpr float RadiaProbeMinFullLeakDistance = 0.1f;
// 지형 카드를 추적하는 걸음 수의 상한이다. 상수에 1을 뺀 8 bit로 담는다.
constexpr uint32 RadiaMaxTerrainTraceSteps = 256;
// half가 담는 가장 큰 값이다.
constexpr float RadiaProbeMaxLeak = 65504.0f;

// 거리장의 값이던 칸에 광선의 값을 담는다(Radia/RadiaRayTrace.rsh).
RadiaProbeConstants RayTraceConstants(const RadiaProbeInputs& inputs,
                                      const RadiaProbeConstants& traced) noexcept {
    const RadiaRayTracingSettings& settings = inputs.settings.rayTracing;
    RadiaProbeConstants constants = traced;
    constants.probeField.x = settings.bias;
    constants.probeField.y = inputs.rayScene.radius;
    constants.probeScale.w = settings.pullback;
    constants.probeFeedback.w =
        (traced.probeFeedback.w & 0xffffu) |
        (uint32{platform::PlatformMath::FloatToHalf(settings.normalBias)} << 16u);
    return constants;
}

bool HasTracedScene(const RadiaProbeHistory& previous) noexcept {
    return !previous.sceneColor.IsNull() && !previous.sceneDepth.IsNull();
}

} // namespace

RayStageNames RayNames() noexcept {
    RayStageNames stages;
    graphics::PipelineBindingNames& names = stages.trace;
    names.bufferViews[0] = RadiaWorldProbeTableName;
    names.bufferViews[1] = RadiaWorldProbeCellsName;
    names.bufferViews[2] = RadiaRemainingCountsName;
    names.bufferViews[3] = RadiaRemainingRaysName;
    names.bufferViews[4] = RaySceneName;
    names.bufferViews[5] = RayGeometriesName;
    names.bufferViews[6] = RayTrianglesName;
    names.bufferViews[7] = RayGpuSceneInstancesName;
    names.bufferViews[8] = RadiaProbePixelsName;
    names.bufferViews[9] = RadiaCardsName;
    names.bufferViews[10] = RadiaMeshCardsName;
    names.bufferViews[11] = RadiaPagesName;
    names.bufferViews[12] = RadiaCardPagesName;
    names.bufferViews[13] = RadiaInstancesName;
    names.writableTextures[0] = RadiaProbeRadianceTargetName;
    names.writableTextures[1] = RadiaProbeHitsTargetName;
    names.writableTextures[2] = RadiaFeedbackTargetName;
    stages.record = RecordNames(names);
    stages.resolve = names;
    // 추적이 끝난 단계는 장면 대신 적힌 히트를 읽는다.
    stages.resolve.bufferViews[4] = RayHitsName;
    stages.resolve.bufferViews[5] = RayHitPlacesName;
    stages.resolve.bufferViews[6] = RayHitLightsName;
    return stages;
}

graphics::PipelineBindingNames FieldNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = RadiaWorldProbeTableName;
    names.bufferViews[1] = RadiaWorldProbeCellsName;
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

graphics::PipelineBindingNames TraceNames(const graphics::PipelineBindingNames& read) noexcept {
    graphics::PipelineBindingNames names = read;
    names.writableTextures[0] = RadiaProbeRadianceTargetName;
    names.writableTextures[1] = RadiaProbeHitsTargetName;
    names.writableBuffers[2] = RadiaRemainingCountsTargetName;
    names.writableBuffers[3] = RadiaRemainingRaysTargetName;
    names.writableTextures[4] = RadiaFeedbackTargetName;
    return names;
}

Result<RadiaWorldProbeBinding> MakeEmptyWorldProbes(RenderGraph& graph) noexcept {
    using Out = Result<RadiaWorldProbeBinding>;
    const shader::ShaderFloat4 rows[RadiaWorldProbeTableHead]{};
    auto table = UploadFloat4Buffer(graph, rows, "RadiaEmptyWorldProbeTable");
    auto cells = engine_compute::UploadRawBuffer(graph, {}, "RadiaEmptyWorldProbeCells");
    auto texture = post_pass::AddEmptyTexture(graph, 1, graphics::PixelFormat::RGBA16Float,
                                              "RadiaEmptyWorldProbeAtlas");
    if (!table || !cells || !texture) {
        return Out::Failure(!table ? table.Error() : !cells ? cells.Error() : texture.Error());
    }

    RadiaWorldProbeBinding binding;
    binding.table = table.Value();
    binding.cells = cells.Value();
    binding.radiance = texture.Value();
    binding.hitDistance = texture.Value();
    return Out::Success(binding);
}

void FillInputs(const RadiaProbeInputs& inputs, const RadiaWorldProbeBinding& worldProbes,
                GraphTexture missing, radia_lighting::GraphViews& views,
                RadiaProbeParameters& out) noexcept {
    const auto orFallback = [&](GraphTexture texture) noexcept {
        return texture.IsNull() ? missing : texture;
    };
    const auto linearClamp = post_pass::BilinearSampler(graphics::AddressMode::Clamp);
    out.sceneDepth.texture = inputs.sceneDepth;
    out.sceneDepth.sampler = radia_lighting::TexelSampler();
    out.gbufferA.view = views.Read(orFallback(inputs.gbufferA));
    out.gbufferB.view = views.Read(orFallback(inputs.gbufferB));
    out.gbufferD.view = views.ReadArray(orFallback(inputs.gbufferD));
    out.sceneVelocity.view = views.Read(orFallback(inputs.velocity));
    out.radiaClosestHzb.view = views.Read(inputs.closestHzb);
    out.radiaProbeNoise.view = views.Read(inputs.blueNoise);

    out.radiaPreviousSceneColor.texture = orFallback(inputs.previous.sceneColor);
    out.radiaPreviousSceneColor.sampler = linearClamp;
    out.radiaPreviousSceneDepth.view = views.Read(orFallback(inputs.previous.sceneDepth));

    FillDistanceFieldBinding(inputs.meshFields, out);
    out.distanceFieldObjectRows.view = inputs.meshFields.gpuRowObjects;
    FillGlobalDistanceFieldBinding(inputs.globalField, out);
    out.globalDistanceFieldPageObjects.view = inputs.globalField.pageObjects;
    FillRaySceneBinding(inputs.rayScene, out);
    out.gpuSceneInstances.view = inputs.rayScene.gpuSceneInstances;
    out.radiaCards.view = inputs.scene.cards;
    out.radiaMeshCards.view = inputs.scene.meshCards;
    out.radiaPages.view = inputs.scene.pages;
    out.radiaCardPages.view = inputs.scene.cardPages;
    out.radiaInstances.view = inputs.scene.instances;
    out.radiaSurfaceDepth.texture = inputs.surface.depth;
    out.radiaSurfaceDepth.sampler = radia_lighting::TexelSampler();
    out.radiaSurfaceValues.texture = inputs.lighting.final;
    out.radiaSurfaceValues.sampler = radia_lighting::TexelSampler();
    out.radiaSkyCube.texture = inputs.skyCube;
    out.radiaSkyCube.sampler = SamplerOverride::Of(SkyLightCubeSampler());
    out.radiaWorldProbeTable.view = worldProbes.table;
    out.radiaWorldProbeCells.view = worldProbes.cells;
    out.radiaWorldProbeRadiance.texture = worldProbes.radiance;
    out.radiaWorldProbeRadiance.sampler = linearClamp;
    out.radiaWorldProbeHitDistance.view = views.Read(worldProbes.hitDistance);
    out.radiaFeedbackTarget.view = views.Write(inputs.feedback.board);
}

uint32 FlagsOf(const RadiaProbeInputs& inputs) noexcept {
    uint32 flags = 0;
    flags |= !inputs.gbufferA.IsNull() ? RadiaProbeFlagGBuffer : 0u;
    flags |= !inputs.gbufferD.IsNull() ? RadiaProbeFlagCustomData : 0u;
    flags |= inputs.clearCoatBottomNormal ? RadiaProbeFlagClearCoatBottomNormal : 0u;
    flags |= HasTracedScene(inputs.previous) ? RadiaProbeFlagPreviousScene : 0u;
    flags |= !inputs.velocity.IsNull() ? RadiaProbeFlagVelocity : 0u;
    return flags;
}

SkyLeak SkyLeakOf(const RadiaProbeInputs& inputs) noexcept {
    const PostRadiaSettings& quality = inputs.quality;
    const auto amountOf = [&](uint32 channel) noexcept {
        return math::Min(math::Max(quality.skylightLeaking, 0.0f) *
                             math::Max(quality.skylightLeakingTint[channel], 0.0f),
                         RadiaProbeMaxLeak);
    };
    const float maxTraceDistance = RadiaMaxTraceDistanceOf(inputs.settings, quality);
    SkyLeak leak;
    leak.amount = Vec3(amountOf(0), amountOf(1), amountOf(2));
    leak.fullDistance =
        math::Clamp(quality.fullSkylightLeakingDistance, RadiaProbeMinFullLeakDistance,
                    math::Max(maxTraceDistance, RadiaProbeMinFullLeakDistance));
    return leak;
}

RadiaProbeConstants MakeConstants(const RadiaProbeInputs& inputs) noexcept {
    const RadiaProbeSettings& probe = inputs.settings.probe;
    const SkyLeak sky = SkyLeakOf(inputs);
    // 비율은 채널마다 half로 담는다.
    const uint32 leak[3] = {platform::PlatformMath::FloatToHalf(sky.amount.x),
                            platform::PlatformMath::FloatToHalf(sky.amount.y),
                            platform::PlatformMath::FloatToHalf(sky.amount.z)};

    RadiaProbeConstants constants{};
    constants.probePreviousColor = shader::ShaderFloat4{
        inputs.previous.sceneColorUvScale.x, inputs.previous.sceneColorUvScale.y,
        inputs.previous.sceneColorUvBias.x, inputs.previous.sceneColorUvBias.y};
    constants.probeField =
        shader::ShaderFloat4{RadiaProbeSurfaceBias, probe.meshTraceDistance,
                             1.0f / RadiaCachedPreExposureOf(inputs.settings), 0.0f};
    const uint32 terrainSteps =
        math::Clamp(inputs.settings.terrainTraceSteps, 1u, RadiaMaxTerrainTraceSteps);
    const uint32 terrainBias =
        platform::PlatformMath::FloatToHalf(inputs.settings.terrainTraceBias);
    constants.probeFeedback = shader::ShaderUint4{
        inputs.feedback.tileSize | (static_cast<uint32>(inputs.feedback.jitter.x) << 8u) |
            (static_cast<uint32>(inputs.feedback.jitter.y) << 16u) | ((terrainSteps - 1u) << 24u),
        inputs.feedback.firstRow, leak[0] | (leak[1] << 16u), leak[2] | (terrainBias << 16u)};
    constants.probeScale = shader::ShaderFloat4{
        inputs.settings.feedback.levelBias, inputs.previous.sceneColorScale, sky.fullDistance,
        math::Max(RadiaProbeMeshTraceEnd, probe.meshTraceDistance)};
    return constants;
}

bool ProbesTraceRays(const RadiaProbeInputs& inputs, const RadiaRayTracePasses& passes,
                     bool feature) noexcept {
    return TracesRays(inputs.settings.rayTracing, inputs.rayScene, passes.trace.shader, feature) &&
           !inputs.rayScene.gpuSceneInstances.IsNull();
}

Result<void> AddRayTracePasses(const SceneGpuFrame& frame, const RadiaProbeInputs& inputs,
                               const RadiaProbeParameters& parameters,
                               const RadiaProbeConstants& constants,
                               const RayTraceRequest& request) noexcept {
    const RayStageNames names = RayNames();
    const RadiaProbeConstants values = RayTraceConstants(inputs, constants);
    const engine_compute::IndirectGroups groups{request.arguments, 0};
    radia_probe::Recorder<RadiaProbeParameters, RadiaProbeConstants> recorder(
        frame, &parameters, values, *inputs.bindings);
    if (!ShadesHits(frame, inputs, request.passes, request.shadesHits, request.rays)) {
        recorder.Add(request.passes.trace, names.trace, request.trace, ComputeGroupCount{}, groups);
        return recorder.Status();
    }

    auto streams = CreateHitStreams(frame.graph, request.rays);
    auto* const staged = frame.graph.AllocateParameters<RadiaProbeParameters>();
    if (!streams || staged == nullptr) {
        return Result<void>::Failure(!streams ? streams.Error() : ErrorCode::OutOfMemory);
    }

    *staged = parameters;
    radia_lighting::GraphViews views(frame.graph);
    FillHitStreams(streams.Value(), views, *staged);
    if (auto made = views.Status(); !made) {
        return made;
    }

    recorder.SetParameters(staged);
    recorder.Add(request.passes.record, names.record, request.record, ComputeGroupCount{}, groups);
    if (auto added = recorder.Status(); !added) {
        return added;
    }

    if (auto lit = AddHitLighting(frame, inputs, streams.Value(), request.rays,
                                  RayHitGroups{groups.buffer, groups.offset}, request.paths);
        !lit) {
        return lit;
    }

    recorder.Add(request.passes.resolve, names.resolve, request.resolve, ComputeGroupCount{},
                 groups);
    return recorder.Status();
}

} // namespace rocks::render::radia_trace
