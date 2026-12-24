#include <Renderer/RadiaVisualizeGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <Platform/Atomics.h>
#include <RenderGraph/GraphParameterCollector.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <Renderer/RendererLog.h>
#include <Renderer/SkyLightGpu.h>
#include <RendererShaders/RadiaShaderParameters.h>
#include <RendererShaders/RadiaShaderParameters.shaderparams.h>
#include <RendererShaders/RadiaShaderTypes.h>
#include <RendererShaders/RendererShaderTypes.h>
#include <Shared/RadiaVisualizeLayout.h>

#include "DistanceFieldBindings.h"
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
    names.writableTextures[0] = RadiaVisualizeOutputName;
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
    default:
        return inputs.lighting.final;
    }
}

bool HasRadiaVisualizeInputs(const RadiaVisualizeInputs& inputs) noexcept {
    return static_cast<uint8>(inputs.mode) >= static_cast<uint8>(RadiaVisualization::Scene) &&
           static_cast<uint8>(inputs.mode) <= LastRadiaVisualization &&
           !inputs.globalField.pageObjects.IsNull() && !inputs.meshFields.objects.IsNull() &&
           !inputs.scene.cards.IsNull() && !inputs.surface.depth.IsNull() &&
           !inputs.lighting.final.IsNull() && !inputs.lighting.pageUpdates.IsNull() &&
           inputs.surface.size != 0 && inputs.bindings != nullptr && !inputs.skyCube.IsNull() &&
           !inputs.sceneColor.IsNull() && inputs.renderSize.x > 0 && inputs.renderSize.y > 0;
}

SamplerOverride RadiaTexelSampler() noexcept {
    graphics::SamplerDesc desc;
    desc.filter = graphics::Filter::Point;
    desc.addressU = graphics::AddressMode::Clamp;
    desc.addressV = graphics::AddressMode::Clamp;
    desc.addressW = graphics::AddressMode::Clamp;
    return SamplerOverride::Of(desc);
}

// 추적 pass 람다가 값으로 잡는 기록이다.
struct RadiaVisualizeRecord {
    explicit RadiaVisualizeRecord(const SharedConstantBindings& source) noexcept
        : bindings(source) {
    }

    SharedConstantBindings bindings;
    SharedConstantSlotMap slotMap;
    const ShaderResourceMap* resourceMap = nullptr;
    const RadiaVisualizeSceneParameters* parameters = nullptr;
    graphics::PipelineHandle pipeline;
    ComputeGroupCount groups;
    RadiaVisualizeSceneConstants constants{};
    uint32* failures = nullptr;
};

void ExecuteRadiaVisualize(GraphPassContext& pass, const RadiaVisualizeRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    commands.SetPipeline(record.pipeline);
    if (!commands.SetDrawConstants(graphics::DrawConstantBytes(record.constants)) ||
        !record.bindings.Apply(commands, record.slotMap) ||
        !pass.SetParameters(*record.resourceMap, record.parameters)) {
        // 틀린 값을 조용히 쓰지 않는다(그래프마다 Error 한 번).
        if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
            Log::Error(LogRenderer, "Renderer Radia visualization could not bind its constants or "
                                    "resources; its image is undefined");
        }

        return;
    }

    commands.Dispatch(record.groups.x, record.groups.y, record.groups.z);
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
        visualize.finestPages ? 1u : 0u, static_cast<uint32>(inputs.frameNumber + 1), 0u, 0u};
    constants.visualizeTrace = shader::ShaderFloat4{
        math::Min(visualize.meshTraceDistance, RadiaVisualizeMaxTraceDistance),
        RadiaVisualizeMaxTraceDistance, static_cast<float>(inputs.surface.size),
        1.0f / RadiaCachedPreExposureOf(inputs.settings)};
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
    parameters->radiaSurfaceDepth.texture = inputs.surface.depth;
    parameters->radiaSurfaceDepth.sampler = RadiaTexelSampler();
    parameters->radiaSurfaceValues.texture = RadiaVisualizeSource(inputs);
    parameters->radiaSurfaceValues.sampler = RadiaTexelSampler();
    parameters->radiaPageUpdateList.view = views.Read(inputs.lighting.pageUpdates);
    parameters->visualizeSkyCube.texture = inputs.skyCube;
    parameters->visualizeSkyCube.sampler = SamplerOverride::Of(SkyLightCubeSampler());
    parameters->radiaVisualizeOutput.view = output;
    auto made = views.Status();
    return made ? Out::Success(parameters) : Out::Failure(made.Error());
}

Result<void> AddRadiaVisualizeTrace(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                    const RadiaVisualizeShaders& opened,
                                    const RadiaVisualizeInputs& inputs,
                                    GraphTextureView output) noexcept {
    ComputePipelineRequest request;
    request.set = &shaders;
    request.computeEntry = opened.scene.entry;
    request.state.bindings = RadiaVisualizeSceneNames();
    request.state.drawConstantBytes = sizeof(RadiaVisualizeSceneConstants);
    auto pipeline = cache.FindOrCreate(request);
    if (!pipeline) {
        Log::Error(LogRenderer,
                   "Renderer Radia visualization pipeline could not be created: {Error}",
                   ErrorCodeName(pipeline.Error()));
        return Result<void>::Failure(pipeline.Error());
    }

    auto parameters = MakeRadiaVisualizeParameters(graph, inputs, output);
    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (!parameters || !failures) {
        return Result<void>::Failure(!parameters ? parameters.Error() : failures.Error());
    }

    GraphPassAccesses accesses(graph);
    if (auto collected = CollectGraphPassAccesses(
            accesses, GraphPassKind::Compute,
            shader::ShaderParameterLayoutOf<RadiaVisualizeSceneParameters>(), parameters.Value(),
            opened.scene.map.Get());
        !collected) {
        return collected;
    }

    RadiaVisualizeRecord record(*inputs.bindings);
    record.slotMap = opened.sceneSlots;
    record.resourceMap = opened.scene.map.Get();
    record.parameters = parameters.Value();
    record.pipeline = pipeline.Value();
    record.groups = post_pass::GroupsOf(inputs.renderSize);
    record.constants = MakeRadiaVisualizeConstants(inputs);
    record.failures = failures.Value();
    auto added = graph.AddPass(
        RadiaVisualizeScenePassName, GraphPassKind::Compute, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept { ExecuteRadiaVisualize(pass, record); });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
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
