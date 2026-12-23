#include <Renderer/TranslucencyLightingVolumeVisualizeGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <Platform/Atomics.h>
#include <RenderGraph/GraphParameterCollector.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>

// 반투명 조명 볼륨 voxel 구 시각화 pass다(Docs/Design/Renderer 52.12절 TLV7a).
namespace rocks::render {

namespace {

TraceScopeName
    TranslucencyLightingVolumeVisualizePassName("Renderer.TranslucencyLightingVolumeVisualize");

// 정육면체 하나의 정점 수(삼각형 열둘 — TranslucencyLightingVolumeVisualize.rsf 표)다.
constexpr uint32 TranslucencyVolumeVisualizeCubeVertices = 36;

// pass 람다가 값으로 잡는 기록이다.
struct TranslucencyLightingVolumeVisualizeRecord {
    const ShaderResourceMap* resourceMap = nullptr;
    const TranslucencyLightingVolumeVisualizeParameters* parameters = nullptr;
    graphics::PipelineHandle pipeline;
    TranslucencyLightingVolumeVisualizeConstants constants{};
    graphics::Viewport viewport;
    graphics::ScissorRect scissor;
    uint32 instanceCount = 0;
    uint32* failures = nullptr;
};

void ExecuteTranslucencyLightingVolumeVisualize(
    GraphPassContext& pass, const TranslucencyLightingVolumeVisualizeRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    commands.SetPipeline(record.pipeline);
    commands.SetViewport(record.viewport);
    commands.SetScissor(record.scissor);
    if (!pass.SetParameters(*record.resourceMap, record.parameters) ||
        !commands.SetDrawConstants(graphics::DrawConstantBytes(record.constants))) {
        // 틀린 값을 조용히 그리지 않는다(그래프마다 Error 한 번).
        if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
            Log::Error(LogRenderer,
                       "Renderer translucency lighting volume visualization could not bind its "
                       "constants or volumes; the voxel spheres are not drawn");
        }

        return;
    }

    commands.Draw(TranslucencyVolumeVisualizeCubeVertices, record.instanceCount);
}

} // namespace

Result<void>
OpenTranslucencyLightingVolumeVisualize(Allocator& allocator, ShaderSet& shaders,
                                        TranslucencyLightingVolumeVisualizeShaders& out) noexcept {
    auto vertex = shaders.FindEntry(TranslucencyLightingVolumeVisualizeVertexType.hash,
                                    shader::NoVertexInputType);
    if (!vertex) {
        return Result<void>::Failure(vertex.Error());
    }

    auto pixel = shaders.FindEntry(TranslucencyLightingVolumeVisualizePixelType.hash,
                                   shader::NoVertexInputType);
    if (!pixel) {
        return Result<void>::Failure(pixel.Error());
    }

    const shader::ShaderBindingLayout* stages[] = {shaders.BindingLayout(vertex.Value()),
                                                   shaders.BindingLayout(pixel.Value())};
    const char* reason = nullptr;
    auto built = ShaderResourceMap::Build(
        allocator, shader::ShaderParameterLayoutOf<TranslucencyLightingVolumeVisualizeParameters>(),
        stages, graphics::PipelineBindingNames{}, &reason);
    if (!built) {
        Log::Error(LogRenderer,
                   "Renderer translucency lighting volume visualization resource map failed: "
                   "{Reason}",
                   reason != nullptr ? reason : "no reason");
        return Result<void>::Failure(built.Error());
    }

    auto map = UniquePtr<ShaderResourceMap>::TryMake(allocator, Move(built.Value()));
    if (!map) {
        return Result<void>::Failure(map.Error());
    }

    out.vertexEntry = vertex.Value();
    out.pixelEntry = pixel.Value();
    out.resourceMap = Move(map.Value());
    return Result<void>::Success();
}

Result<void> AddTranslucencyLightingVolumeVisualizePasses(
    RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
    const TranslucencyLightingVolumeVisualizeShaders& opened,
    const TranslucencyLightingVolumeVisualizeInputs& inputs) noexcept {
    const int32 dim = inputs.settings.dim;
    if (!opened.IsOpen() || inputs.sceneColor.IsNull() || inputs.sceneDepth.IsNull() ||
        dim < TranslucencyLightingVolumeMinDim || dim > TranslucencyLightingVolumeMaxDim) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    GraphicsPipelineRequest request;
    request.set = &shaders;
    request.vertexEntry = opened.vertexEntry;
    request.pixelEntry = opened.pixelEntry;
    request.state.colorTargetCount = 1;
    request.state.colorFormats[0] = RendererSceneColorFormat;
    request.state.blend[0].writeMask = graphics::ColorWriteMask::Red |
                                       graphics::ColorWriteMask::Green |
                                       graphics::ColorWriteMask::Blue;
    request.state.depthFormat = inputs.depthFormat;
    request.state.depthStencil.depthTest = true;
    request.state.depthStencil.depthWrite = true;
    // UE CF_DepthNear(reversed-Z — 같은 깊이는 그리지 않는다)다.
    request.state.depthStencil.depthCompare = graphics::CompareFunction::Greater;
    request.state.raster.cullMode = graphics::CullMode::None;
    request.state.drawConstantBytes = sizeof(TranslucencyLightingVolumeVisualizeConstants);
    auto pipeline = cache.FindOrCreate(request);
    if (!pipeline) {
        Log::Error(LogRenderer,
                   "Renderer translucency lighting volume visualization pipeline could not be "
                   "created: {Error}",
                   ErrorCodeName(pipeline.Error()));
        return Result<void>::Failure(pipeline.Error());
    }

    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (!failures) {
        return Result<void>::Failure(failures.Error());
    }

    for (uint32 cascade = 0; cascade < TranslucencyLightingVolumeCascadeCount; ++cascade) {
        if (!TranslucencyVolumeVisualizesCascade(inputs.settings, cascade)) {
            continue;
        }

        if (inputs.volume.ambient[cascade].IsNull() ||
            inputs.volume.directional[cascade].IsNull()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto* parameters =
            graph.AllocateParameters<TranslucencyLightingVolumeVisualizeParameters>();
        if (parameters == nullptr) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        parameters->visualizeAmbient.texture = inputs.volume.ambient[cascade];
        parameters->visualizeDirectional.texture = inputs.volume.directional[cascade];

        GraphColorTarget color;
        color.texture = inputs.sceneColor;
        color.load = GraphLoadAction::Load;
        GraphDepthTarget depth;
        depth.texture = inputs.sceneDepth;
        depth.depthLoad = GraphLoadAction::Load;
        depth.stencilLoad = GraphLoadAction::Load;
        GraphPassAccesses accesses(graph);
        accesses.ColorTarget(color).DepthTarget(depth);
        if (auto collected = CollectGraphPassAccesses(
                accesses, GraphPassKind::Raster,
                shader::ShaderParameterLayoutOf<TranslucencyLightingVolumeVisualizeParameters>(),
                parameters, opened.resourceMap.Get());
            !collected) {
            return collected;
        }

        TranslucencyLightingVolumeVisualizeRecord record;
        record.resourceMap = opened.resourceMap.Get();
        record.parameters = parameters;
        record.pipeline = pipeline.Value();
        const shader::ShaderFloat4& volumeMin =
            cascade == 0 ? inputs.space.translucencyLightingVolumeMinInner
                         : inputs.space.translucencyLightingVolumeMinOuter;
        const shader::ShaderFloat4& invSize =
            cascade == 0 ? inputs.space.translucencyLightingVolumeInvSizeInner
                         : inputs.space.translucencyLightingVolumeInvSizeOuter;
        record.constants.visualizeToClip = inputs.translatedWorldToClip;
        record.constants.visualizeMin =
            shader::ShaderFloat4{volumeMin.x, volumeMin.y, volumeMin.z, invSize.w};
        record.constants.visualizeParameters =
            shader::ShaderFloat4{TranslucencyVolumeProbeRadius(inputs.settings, cascade),
                                 inputs.preExposure, static_cast<float>(dim), 0.0f};
        record.viewport = graphics::Viewport{static_cast<float>(inputs.viewRectMin.x),
                                             static_cast<float>(inputs.viewRectMin.y),
                                             static_cast<float>(inputs.renderSize.x),
                                             static_cast<float>(inputs.renderSize.y),
                                             0.0f,
                                             1.0f};
        record.scissor = graphics::ScissorRect{
            static_cast<uint32>(inputs.viewRectMin.x), static_cast<uint32>(inputs.viewRectMin.y),
            static_cast<uint32>(inputs.renderSize.x), static_cast<uint32>(inputs.renderSize.y)};
        record.instanceCount =
            static_cast<uint32>(dim) * static_cast<uint32>(dim) * static_cast<uint32>(dim);
        record.failures = failures.Value();
        if (auto added = graph.AddPass(TranslucencyLightingVolumeVisualizePassName,
                                       GraphPassKind::Raster, GraphPassFlags::None, accesses,
                                       [record](GraphPassContext& pass) noexcept {
                                           ExecuteTranslucencyLightingVolumeVisualize(pass, record);
                                       });
            !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::render
