#include <Renderer/PolyteVisualizeGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <Graphics/PipelineState.h>
#include <Platform/Atomics.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/FullscreenPass.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/PolyteViewGpu.h>
#include <Renderer/PostCanvasText.h>
#include <Renderer/RendererLog.h>
#include <Renderer/SceneGpuFrame.h>
#include <RendererShaders/PolyteShaderParameters.h>
#include <RendererShaders/PolyteShaderParameters.shaderparams.h>
#include <RendererShaders/PolyteShaderTypes.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <Shared/PolyteVisibilityLayout.h>

#include "EngineComputeDispatch.h"
#include "PostPassHelpers.h"
#include "RadiaLightingPasses.h"

namespace rocks::render {

static_assert(polyte_layout::PolyteVisualizeTriangles ==
                  static_cast<uint32>(PolyteVisualization::Triangles) &&
              polyte_layout::PolyteVisualizeClusters ==
                  static_cast<uint32>(PolyteVisualization::Clusters) &&
              polyte_layout::PolyteVisualizeRasterMode ==
                  static_cast<uint32>(PolyteVisualization::RasterMode));

namespace polyte_visualize {

TraceScopeName PassName("Renderer.PolyteVisualize");

constexpr int32 LabelX = 20;
constexpr int32 LabelY = 20;
constexpr int32 LabelStep = 14;
constexpr LinearColor LabelColor{1.0f, 1.0f, 0.0f, 1.0f};

graphics::PipelineBindingNames BindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = PolyteVisibleReadName;
    return names;
}

// 그린 것이 없는 view가 묶는 빈 visibility buffer다. 셰이더가 읽지 않는다.
Result<GraphTexture> VisibilityOf(RenderGraph& graph, const PolyteViewOutput& drawn) noexcept {
    return drawn.IsEmpty() ? post_pass::AddEmptyTexture(graph, 1, graphics::PixelFormat::R64Uint,
                                                        "PolyteVisualizeEmpty")
                           : Result<GraphTexture>::Success(drawn.visibility.texture);
}

Result<GraphBufferView> VisibleOf(RenderGraph& graph, const PolyteViewOutput& drawn) noexcept {
    if (drawn.IsEmpty()) {
        return engine_compute::UploadRawBuffer(graph, Span<const uint8>(),
                                               "PolyteVisualizeNoClusters");
    }

    radia_lighting::GraphViews views(graph);
    const GraphBufferView view = views.Read(drawn.culled.visible);
    if (auto made = views.Status(); !made) {
        return Result<GraphBufferView>::Failure(made.Error());
    }

    return Result<GraphBufferView>::Success(view);
}

PolyteVisualizeConstants MakeConstants(const PolyteVisualizeInputs& inputs) noexcept {
    const shader::ShaderFloat4x4& projection = inputs.view->viewToClip;
    const bool ortho = projection[2][3] == 0.0f;
    const uint32 mode = inputs.drawn->IsEmpty() ? 0u : static_cast<uint32>(inputs.mode);
    PolyteVisualizeConstants constants{};
    constants.polyteVisualizeDepth = shader::ShaderUint4{
        static_cast<uint32>(inputs.depthOrigin.x), static_cast<uint32>(inputs.depthOrigin.y),
        static_cast<uint32>(inputs.renderSize.x), static_cast<uint32>(inputs.renderSize.y)};
    constants.polyteVisualizeTarget =
        shader::ShaderUint4{static_cast<uint32>(inputs.targetSize.x),
                            static_cast<uint32>(inputs.targetSize.y), mode, ortho ? 1u : 0u};
    constants.polyteVisualizeProjection = shader::ShaderFloat4{projection[0][0], projection[1][1],
                                                               projection[2][0], projection[2][1]};
    constants.polyteVisualizePlane = shader::ShaderFloat4{projection[2][2], 0.0f, 0.0f, 0.0f};
    return constants;
}

bool IsComplete(const PolyteVisualizeInputs& inputs) noexcept {
    const auto positive = [](IntVec2 size) noexcept { return size.x > 0 && size.y > 0; };
    return inputs.mode != PolyteVisualization::None && inputs.drawn != nullptr &&
           inputs.view != nullptr && !inputs.sceneDepth.IsNull() && !inputs.color.IsNull() &&
           !inputs.target.IsNull() && positive(inputs.renderSize) && positive(inputs.targetSize) &&
           inputs.depthOrigin.x >= 0 && inputs.depthOrigin.y >= 0;
}

} // namespace polyte_visualize

uint32 AddPolyteVisualizationLabels(PostCanvasText& canvas, PolyteVisualization mode) noexcept {
    uint32 count = 0;
    const auto add = [&canvas, &count](const char* text) noexcept {
        const int32 y =
            polyte_visualize::LabelY + polyte_visualize::LabelStep * static_cast<int32>(count);
        count += canvas.AddShadowedString(polyte_visualize::LabelX, y, StringView(text),
                                          polyte_visualize::LabelColor)
                     ? 1u
                     : 0u;
    };
    switch (mode) {
    case PolyteVisualization::None:
        break;
    case PolyteVisualization::Triangles:
        add("Polyte Triangles");
        break;
    case PolyteVisualization::Clusters:
        add("Polyte Clusters");
        break;
    case PolyteVisualization::RasterMode:
        add("Polyte Raster Mode");
        add("Blue: software");
        add("Orange: hardware");
        break;
    }

    return count;
}

PolyteVisualizeGpu::PolyteVisualizeGpu(Allocator& allocator) noexcept : allocator_(&allocator) {
}

Result<void> PolyteVisualizeGpu::Open(ShaderSet& shaders) noexcept {
    auto vertex = shaders.FindEntry(FullscreenTriangleVertexType.hash, shader::NoVertexInputType);
    if (!vertex) {
        return Result<void>::Failure(vertex.Error());
    }

    auto opened = post_pass::OpenPass(*allocator_, shaders, PolyteVisualizePixelType, 0,
                                      shader::ShaderParameterLayoutOf<PolyteVisualizeParameters>(),
                                      polyte_visualize::BindingNames(), vertex.Value());
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    shader_ = Move(opened.Value());
    return Result<void>::Success();
}

Result<void> PolyteVisualizeGpu::AddPass(const SceneGpuFrame& frame,
                                         const PolyteVisualizeInputs& inputs) const noexcept {
    if (!IsOpen() || !polyte_visualize::IsComplete(inputs)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto request = FullscreenPipelineRequest(frame.shaders, shader_.entry, inputs.targetFormat);
    if (!request) {
        return Result<void>::Failure(request.Error());
    }

    RenderGraph& graph = frame.graph;
    auto visibility = polyte_visualize::VisibilityOf(graph, *inputs.drawn);
    auto visible = polyte_visualize::VisibleOf(graph, *inputs.drawn);
    if (!visibility || !visible) {
        return Result<void>::Failure(!visibility ? visibility.Error() : visible.Error());
    }

    auto visibilityView = graph.CreateTextureView(visibility.Value(), graphics::TextureViewDesc{});
    auto failures = graph.Arena().TryNew<uint32>(0u);
    auto* parameters = graph.AllocateParameters<PolyteVisualizeParameters>();
    if (!visibilityView || !failures || parameters == nullptr) {
        return Result<void>::Failure(!visibilityView ? visibilityView.Error()
                                                     : ErrorCode::OutOfMemory);
    }

    parameters->polyteVisibleRead.view = visible.Value();
    parameters->polyteVisibilityRead.view = visibilityView.Value();
    parameters->polyteSceneColor.texture = inputs.color;
    parameters->polyteSceneDepth.texture = inputs.sceneDepth;

    GraphPassAccesses accesses(graph);
    GraphColorTarget target;
    target.texture = inputs.target;
    target.load = GraphLoadAction::DontCare;
    accesses.ColorTarget(target);
    const ShaderResourceMap* const map = shader_.map.Get();
    if (auto collected = CollectGraphPassAccesses(
            accesses, GraphPassKind::Raster,
            shader::ShaderParameterLayoutOf<PolyteVisualizeParameters>(), parameters, map);
        !collected) {
        return collected;
    }

    GraphicsPipelineRequest pipeline = request.Value();
    pipeline.state.drawConstantBytes = sizeof(PolyteVisualizeConstants);
    pipeline.state.bindings = polyte_visualize::BindingNames();
    const PolyteVisualizeConstants constants = polyte_visualize::MakeConstants(inputs);
    const IntVec2 size = inputs.targetSize;
    uint32* const failed = failures.Value();
    auto added = graph.AddFullscreenPass(
        polyte_visualize::PassName, GraphPassFlags::None, accesses, frame.cache, pipeline,
        [map, parameters, constants, size, failed](GraphPassContext& pass) noexcept {
            graphics::CommandContext& commands = pass.Commands();
            commands.SetViewport(post_pass::RectViewport(IntVec2(0, 0), size));
            commands.SetScissor(post_pass::RectScissor(IntVec2(0, 0), size));
            if ((!pass.SetParameters(*map, parameters).IsOk() ||
                 !commands.SetDrawConstants(graphics::DrawConstantBytes(constants)).IsOk()) &&
                platform::AtomicFetchAdd(failed, 1u) == 0) {
                Log::Error(LogRenderer, "The Polyte visualization could not bind its resources; "
                                        "its image is undefined");
            }
        });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

} // namespace rocks::render
