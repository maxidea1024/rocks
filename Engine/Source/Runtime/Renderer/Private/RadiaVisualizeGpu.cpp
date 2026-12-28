#include <Renderer/RadiaVisualizeGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Platform/Memory.h>
#include <Renderer/RadiaRadiosityLayout.h>
#include <Renderer/RendererLog.h>
#include <Renderer/SkyLightGpu.h>
#include <RendererShaders/RadiaShaderParameters.h>
#include <RendererShaders/RadiaShaderParameters.shaderparams.h>
#include <RendererShaders/RadiaShaderTypes.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <Shared/RadiaVisualizeLayout.h>

#include "DistanceFieldBindings.h"
#include "EngineComputeDispatch.h"
#include "PostPassHelpers.h"
#include "RadiaLightingPasses.h"

namespace rocks::render {

static_assert(static_cast<uint32>(RadiaVisualization::Scene) == RadiaVisualizeScene);
static_assert(static_cast<uint32>(RadiaVisualization::SurfaceCache) == RadiaVisualizeSurfaceCache);
static_assert(static_cast<uint32>(RadiaVisualization::GeometryNormals) ==
              RadiaVisualizeGeometryNormals);
static_assert(static_cast<uint32>(RadiaVisualization::Albedo) == RadiaVisualizeAlbedo);
static_assert(static_cast<uint32>(RadiaVisualization::Normals) == RadiaVisualizeNormals);
static_assert(static_cast<uint32>(RadiaVisualization::Emissive) == RadiaVisualizeEmissive);
static_assert(static_cast<uint32>(RadiaVisualization::CardWeights) == RadiaVisualizeCardWeights);
static_assert(static_cast<uint32>(RadiaVisualization::DirectLighting) ==
              RadiaVisualizeDirectLighting);
static_assert(static_cast<uint32>(RadiaVisualization::DirectLightingUpdates) ==
              RadiaVisualizeDirectLightingUpdates);
static_assert(static_cast<uint32>(RadiaVisualization::IndirectLighting) ==
              RadiaVisualizeIndirectLighting);
static_assert(static_cast<uint32>(RadiaVisualization::IndirectLightingUpdates) ==
              RadiaVisualizeIndirectLightingUpdates);
static_assert(static_cast<uint32>(RadiaVisualization::RadiosityFrames) ==
              RadiaVisualizeRadiosityFrames);

namespace {

TraceScopeName RadiaVisualizeScenePassName("Renderer.RadiaVisualizeScene");

// 전역 거리장을 추적하는 거리(cm)다(UE r.Lumen.Visualize.MaxTraceDistance).
constexpr float RadiaVisualizeMaxTraceDistance = 100000.0f;

graphics::PipelineBindingNames RadiaVisualizeSceneNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = DistanceFieldObjectsName;
    names.bufferViews[1] = DistanceFieldAssetsName;
    names.bufferViews[2] = DistanceFieldIndirectionName;
    names.bufferViews[3] = GlobalDistanceFieldClipmapsName;
    names.bufferViews[4] = GlobalDistanceFieldPageTableName;
    names.bufferViews[5] = GlobalDistanceFieldPageObjectsName;
    names.bufferViews[6] = RadiaCardsName;
    names.bufferViews[7] = RadiaMeshCardsName;
    names.bufferViews[8] = RadiaPagesName;
    names.bufferViews[9] = RadiaCardPagesName;
    names.bufferViews[10] = RadiaInstancesName;
    names.bufferViews[11] = RadiaPageUpdateListName;
    names.bufferViews[12] = RadiaHeightfieldsName;
    names.writableTextures[0] = RadiaVisualizeOutputName;
    names.writableTextures[1] = RadiaFeedbackTargetName;
    return names;
}

// 종류가 읽는 atlas다. GeometryNormals는 값을 쓰지 않는다.
GraphTexture RadiaVisualizeSource(const RadiaVisualizeInputs& inputs) noexcept {
    switch (inputs.mode) {
    case RadiaVisualization::Albedo:
    case RadiaVisualization::CardWeights:
        return inputs.surface.albedo;
    case RadiaVisualization::Normals:
        return inputs.surface.normal;
    case RadiaVisualization::Emissive:
        return inputs.surface.emissive;
    case RadiaVisualization::DirectLighting:
    case RadiaVisualization::DirectLightingUpdates:
        return inputs.lighting.direct;
    case RadiaVisualization::IndirectLighting:
    case RadiaVisualization::IndirectLightingUpdates:
    case RadiaVisualization::RadiosityFrames:
        return inputs.lighting.indirect;
    default:
        return inputs.lighting.final;
    }
}

bool HasRadiaVisualizeInputs(const RadiaVisualizeInputs& inputs) noexcept {
    return static_cast<uint8>(inputs.mode) >= static_cast<uint8>(RadiaVisualization::Scene) &&
           static_cast<uint8>(inputs.mode) <= LastRadiaVisualization &&
           !inputs.globalField.pageObjects.IsNull() && !inputs.meshFields.objects.IsNull() &&
           !inputs.scene.cards.IsNull() && !inputs.surface.depth.IsNull() &&
           !inputs.feedback.board.IsNull() && !inputs.lighting.final.IsNull() &&
           !inputs.lighting.pageUpdates.IsNull() && inputs.surface.size != 0 &&
           inputs.bindings != nullptr && !inputs.skyCube.IsNull() && !inputs.sceneColor.IsNull() &&
           inputs.renderSize.x > 0 && inputs.renderSize.y > 0;
}

RadiaVisualizeSceneConstants
MakeRadiaVisualizeConstants(const RadiaVisualizeInputs& inputs) noexcept {
    const RadiaVisualizeSettings& visualize = inputs.settings.visualize;
    RadiaVisualizeSceneConstants constants{};
    constants.visualizeControl = shader::ShaderUint4{
        static_cast<uint32>(inputs.renderSize.x), static_cast<uint32>(inputs.renderSize.y),
        inputs.meshFields.objectCount, static_cast<uint32>(inputs.mode)};
    // 페이지를 비춘 프레임은 1을 더해 적는다(0은 비춘 적이 없다).
    constants.visualizeOptions = shader::ShaderUint4{
        visualize.finestPages ? 1u : 0u, static_cast<uint32>(inputs.frameNumber + 1),
        RadiosityHistoryLimit(inputs.settings.radiosity), 0u};
    constants.visualizeTrace = shader::ShaderFloat4{
        math::Min(visualize.meshTraceDistance, RadiaVisualizeMaxTraceDistance),
        RadiaVisualizeMaxTraceDistance, static_cast<float>(inputs.surface.size),
        1.0f / RadiaCachedPreExposureOf(inputs.settings)};
    constants.visualizeFeedback = shader::ShaderUint4{
        inputs.feedback.tileSize, static_cast<uint32>(inputs.feedback.jitter.x),
        static_cast<uint32>(inputs.feedback.jitter.y), inputs.feedback.firstRow};
    constants.visualizeFeedbackScale.x = inputs.settings.feedback.levelBias;
    constants.visualizeTerrain =
        shader::ShaderUint4{inputs.scene.heightfieldCount, inputs.settings.terrainTraceSteps,
                            platform::BitCast<uint32>(inputs.settings.terrainTraceBias), 0u};
    return constants;
}

Result<const RadiaVisualizeSceneParameters*>
MakeRadiaVisualizeParameters(RenderGraph& graph, const RadiaVisualizeInputs& inputs,
                             GraphTextureView output) noexcept {
    using Out = Result<const RadiaVisualizeSceneParameters*>;
    auto* parameters = graph.AllocateParameters<RadiaVisualizeSceneParameters>();
    if (parameters == nullptr) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    radia_lighting::GraphViews views(graph);
    FillDistanceFieldBinding(inputs.meshFields, *parameters);
    FillGlobalDistanceFieldBinding(inputs.globalField, *parameters);
    parameters->globalDistanceFieldPageObjects.view = inputs.globalField.pageObjects;
    parameters->radiaCards.view = inputs.scene.cards;
    parameters->radiaMeshCards.view = inputs.scene.meshCards;
    parameters->radiaPages.view = inputs.scene.pages;
    parameters->radiaCardPages.view = inputs.scene.cardPages;
    parameters->radiaInstances.view = inputs.scene.instances;
    parameters->radiaHeightfields.view = inputs.scene.heightfields;
    parameters->radiaSurfaceDepth.texture = inputs.surface.depth;
    parameters->radiaSurfaceDepth.sampler = radia_lighting::TexelSampler();
    parameters->radiaSurfaceValues.texture = RadiaVisualizeSource(inputs);
    parameters->radiaSurfaceValues.sampler = radia_lighting::TexelSampler();
    parameters->radiaPageUpdateList.view = views.Read(inputs.lighting.pageUpdates);
    parameters->visualizeSkyCube.texture = inputs.skyCube;
    parameters->visualizeSkyCube.sampler = SamplerOverride::Of(SkyLightCubeSampler());
    parameters->radiaVisualizeOutput.view = output;
    parameters->radiaFeedbackTarget.view = views.Write(inputs.feedback.board);
    auto made = views.Status();
    return made ? Out::Success(parameters) : Out::Failure(made.Error());
}

Result<void> AddRadiaVisualizeTrace(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                    const RadiaVisualizeShaders& opened,
                                    const RadiaVisualizeInputs& inputs,
                                    GraphTextureView output) noexcept {
    auto parameters = MakeRadiaVisualizeParameters(graph, inputs, output);
    if (!parameters) {
        return Result<void>::Failure(parameters.Error());
    }

    return engine_compute::AddSharedDispatch(
        graph, cache, shaders, opened.scene.entry, *opened.scene.map, RadiaVisualizeSceneNames(),
        parameters.Value(), MakeRadiaVisualizeConstants(inputs), *inputs.bindings,
        opened.sceneSlots, post_pass::GroupsOf(inputs.renderSize), RadiaVisualizeScenePassName);
}

} // namespace

Result<void> OpenRadiaVisualize(Allocator& allocator, ShaderSet& shaders,
                                const SharedConstantSlotTable& slots,
                                RadiaVisualizeShaders& out) noexcept {
    auto scene =
        post_pass::OpenPass(allocator, shaders, RadiaVisualizeSceneComputeType, 0,
                            shader::ShaderParameterLayoutOf<RadiaVisualizeSceneParameters>(),
                            RadiaVisualizeSceneNames());
    if (!scene) {
        return Result<void>::Failure(scene.Error());
    }

    const char* reason = nullptr;
    const shader::ShaderBindingLayout* stages[] = {shaders.BindingLayout(scene.Value().entry)};
    auto slotMap = SharedConstantSlotMap::Build(slots, stages, &reason);
    if (!slotMap) {
        Log::Error(LogRenderer, "Renderer Radia visualization shared constant map failed: {Reason}",
                   reason != nullptr ? reason : "no reason");
        return Result<void>::Failure(slotMap.Error());
    }

    out.scene = Move(scene.Value());
    out.sceneSlots = slotMap.Value();
    return Result<void>::Success();
}

Result<void> AddRadiaVisualizePasses(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                     const RadiaVisualizeShaders& opened,
                                     const DistanceFieldVisualizeShaders& applyShaders,
                                     const RadiaVisualizeInputs& inputs) noexcept {
    if (!opened.IsOpen() || !applyShaders.IsOpen() || !HasRadiaVisualizeInputs(inputs)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto image = post_pass::CreateTarget(graph, true, inputs.renderSize,
                                         graphics::PixelFormat::RGBA16Float, "RadiaVisualize");
    if (!image) {
        return Result<void>::Failure(image.Error());
    }

    if (auto traced =
            AddRadiaVisualizeTrace(graph, cache, shaders, opened, inputs, image.Value().write);
        !traced) {
        return traced;
    }

    DistanceFieldVisualizeImage apply;
    apply.image = image.Value().texture;
    apply.imageSize = inputs.renderSize;
    apply.sceneColor = inputs.sceneColor;
    apply.viewRectMin = inputs.viewRectMin;
    apply.renderSize = inputs.renderSize;
    return AddDistanceFieldVisualizeApplyPass(graph, cache, applyShaders, apply);
}

} // namespace rocks::render
