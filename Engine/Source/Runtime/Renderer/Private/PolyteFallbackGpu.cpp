#include <Renderer/PolyteFallbackGpu.h>

#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <Graphics/PipelineState.h>
#include <Platform/Atomics.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/InstanceCullingGpu.h>
#include <Renderer/PolyteFallbackRows.h>
#include <Renderer/PolyteVisualizeGpu.h>
#include <Renderer/RendererLog.h>
#include <Renderer/SceneGpuFrame.h>
#include <RendererShaders/PolyteShaderParameters.h>
#include <RendererShaders/PolyteShaderParameters.shaderparams.h>
#include <RendererShaders/PolyteShaderTypes.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <Shared/PolyteVisibilityLayout.h>

#include "PolyteVisualizeConstants.h"
#include "PostPassHelpers.h"

namespace rocks::render {

namespace polyte_fallback {

namespace layout = polyte_layout;

TraceScopeName PassName("Renderer.PolyteFallback");

graphics::PipelineBindingNames BindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = PolyteSceneName;
    names.bufferViews[1] = PolyteFallbackBoxesName;
    names.bufferViews[2] = PolyteFallbackCameraName;
    return names;
}

struct DrawRecord {
    const ShaderResourceMap* map = nullptr;
    const PolyteFallbackParameters* parameters = nullptr;
    graphics::PipelineHandle pipeline;
    PolyteVisualizeConstants constants{};
    uint32 boxCount = 0;
    IntVec2 size;
    uint32* failures = nullptr;
};

void Execute(GraphPassContext& pass, const DrawRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    commands.SetPipeline(record.pipeline);
    commands.SetViewport(post_pass::RectViewport(IntVec2(0, 0), record.size));
    commands.SetScissor(post_pass::RectScissor(IntVec2(0, 0), record.size));
    if (!pass.SetParameters(*record.map, record.parameters).IsOk() ||
        !commands.SetDrawConstants(graphics::DrawConstantBytes(record.constants)).IsOk()) {
        if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
            Log::Error(LogRenderer, "The Polyte fallback pass could not bind its resources; the "
                                    "reasons are not painted");
        }

        return;
    }

    commands.Draw(layout::PolyteFallbackBoxVertices, record.boxCount);
}

Result<GraphBufferView> UploadCamera(RenderGraph& graph, const ViewConstants& view) noexcept {
    shader::ShaderFloat4 rows[layout::PolyteFallbackCameraFloat4Count] = {};
    const auto matrix = [&rows](uint32 first, const shader::ShaderFloat4x4& value) noexcept {
        for (uint32 row = 0; row < 4; ++row) {
            rows[first + row] =
                shader::ShaderFloat4{value[row][0], value[row][1], value[row][2], value[row][3]};
        }
    };
    const shader::ShaderFloat3& high = view.cameraPositionHigh;
    const shader::ShaderFloat3& low = view.cameraPositionLow;
    matrix(layout::PolyteFallbackClip, view.translatedWorldToClip);
    matrix(layout::PolyteFallbackInverseClip, view.clipToTranslatedWorld);
    rows[layout::PolyteFallbackCameraHigh] = shader::ShaderFloat4{high.x, high.y, high.z, 0.0f};
    rows[layout::PolyteFallbackCameraLow] = shader::ShaderFloat4{low.x, low.y, low.z, 0.0f};
    return UploadFloat4Buffer(graph, Span<const shader::ShaderFloat4>(rows),
                              "PolyteFallbackCamera");
}

Result<GraphBufferView> UploadBoxes(RenderGraph& graph,
                                    Span<const PolyteFallbackBox> boxes) noexcept {
    return UploadUintBuffer(
        graph, Span<const uint32>(&boxes[0].gpuRow, boxes.Size() * layout::PolyteFallbackBoxWords),
        "PolyteFallbackBoxes");
}

} // namespace polyte_fallback

PolyteFallbackGpu::PolyteFallbackGpu(Allocator& allocator) noexcept : allocator_(&allocator) {
}

Result<void> PolyteFallbackGpu::Open(ShaderSet& shaders) noexcept {
    auto vertex = shaders.FindEntry(PolyteFallbackVertexType.hash, shader::NoVertexInputType, 0);
    if (!vertex) {
        return Result<void>::Failure(vertex.Error());
    }

    auto pass = post_pass::OpenPass(*allocator_, shaders, PolyteFallbackPixelType, 0,
                                    shader::ShaderParameterLayoutOf<PolyteFallbackParameters>(),
                                    polyte_fallback::BindingNames(), vertex.Value());
    if (!pass) {
        return Result<void>::Failure(pass.Error());
    }

    shader_ = Move(pass.Value());
    vertexEntry_ = vertex.Value();
    return Result<void>::Success();
}

Result<void> PolyteFallbackGpu::AddPass(const SceneGpuFrame& frame,
                                        const PolyteVisualizeInputs& inputs,
                                        GraphTextureView visibility) const noexcept {
    if (!IsOpen() || inputs.fallbacks == nullptr || inputs.scene.IsNull() || visibility.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const Span<const PolyteFallbackBox> all = inputs.fallbacks->boxes.View();
    if (all.IsEmpty()) {
        return Result<void>::Success();
    }

    if (all.Size() > NumericLimits<uint32>::Max() / polyte_layout::PolyteFallbackBoxWords) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    GraphicsPipelineRequest request;
    request.set = &frame.shaders;
    request.vertexEntry = vertexEntry_;
    request.pixelEntry = shader_.entry;
    request.state.topology = graphics::PrimitiveTopology::TriangleList;
    request.state.colorTargetCount = 1;
    request.state.colorFormats[0] = inputs.targetFormat;
    // 카메라가 상자 안이면 앞면이 잘리고, 뒤집힌 인스턴스는 도는 방향이 반대다.
    request.state.raster.cullMode = graphics::CullMode::None;
    request.state.drawConstantBytes = sizeof(PolyteVisualizeConstants);
    request.state.bindings = polyte_fallback::BindingNames();
    auto pipeline = frame.cache.FindOrCreate(request);
    if (!pipeline) {
        Log::Error(LogRenderer, "The Polyte fallback pipeline could not be created: {Error}",
                   ErrorCodeName(pipeline.Error()));
        return Result<void>::Failure(pipeline.Error());
    }

    RenderGraph& graph = frame.graph;
    const auto camera = polyte_fallback::UploadCamera(graph, *inputs.view);
    const auto boxes = polyte_fallback::UploadBoxes(graph, all);
    auto failures = graph.Arena().TryNew<uint32>(0u);
    auto* parameters = graph.AllocateParameters<PolyteFallbackParameters>();
    if (!camera || !boxes || !failures || parameters == nullptr) {
        return Result<void>::Failure(!camera  ? camera.Error()
                                     : !boxes ? boxes.Error()
                                              : ErrorCode::OutOfMemory);
    }

    parameters->polyteScene.view = inputs.scene;
    parameters->polyteFallbackBoxes.view = boxes.Value();
    parameters->polyteFallbackCamera.view = camera.Value();
    parameters->polyteVisibilityRead.view = visibility;
    parameters->polyteSceneColor.texture = inputs.color;
    parameters->polyteSceneDepth.texture = inputs.sceneDepth;

    polyte_fallback::DrawRecord record;
    record.map = shader_.map.Get();
    record.parameters = parameters;
    record.pipeline = pipeline.Value();
    record.constants = MakePolyteVisualizeConstants(inputs);
    record.boxCount = static_cast<uint32>(all.Size());
    record.size = inputs.targetSize;
    record.failures = failures.Value();

    GraphPassAccesses accesses(graph);
    GraphColorTarget color;
    color.texture = inputs.target;
    color.load = GraphLoadAction::Load;
    accesses.ColorTarget(color);
    if (auto collected = CollectGraphPassAccesses(
            accesses, GraphPassKind::Raster,
            shader::ShaderParameterLayoutOf<PolyteFallbackParameters>(), parameters, record.map);
        !collected) {
        return collected;
    }

    auto added = graph.AddPass(
        polyte_fallback::PassName, GraphPassKind::Raster, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept { polyte_fallback::Execute(pass, record); });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

} // namespace rocks::render
