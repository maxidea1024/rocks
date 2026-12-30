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
#include <Renderer/InstanceCullingGpu.h>
#include <Renderer/PolyteViewGpu.h>
#include <Renderer/RendererLog.h>
#include <Renderer/SceneGpuFrame.h>
#include <RendererShaders/PolyteShaderParameters.h>
#include <RendererShaders/PolyteShaderParameters.shaderparams.h>
#include <RendererShaders/PolyteShaderTypes.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <Shared/PolyteVisibilityLayout.h>

#include "EngineComputeDispatch.h"
#include "PolyteVisualizeConstants.h"
#include "PostPassHelpers.h"
#include "RadiaLightingPasses.h"

namespace rocks::render {

// 셰이더의 종류와 같은 값이다.
#define ROCKS_CHECK_POLYTE_VISUALIZATION(name)                                                     \
    static_assert(polyte_layout::PolyteVisualize##name ==                                          \
                  static_cast<uint32>(PolyteVisualization::name))
ROCKS_CHECK_POLYTE_VISUALIZATION(Triangles);
ROCKS_CHECK_POLYTE_VISUALIZATION(Clusters);
ROCKS_CHECK_POLYTE_VISUALIZATION(RasterMode);
ROCKS_CHECK_POLYTE_VISUALIZATION(Mask);
ROCKS_CHECK_POLYTE_VISUALIZATION(Groups);
ROCKS_CHECK_POLYTE_VISUALIZATION(Instances);
ROCKS_CHECK_POLYTE_VISUALIZATION(Pages);
ROCKS_CHECK_POLYTE_VISUALIZATION(RasterBins);
ROCKS_CHECK_POLYTE_VISUALIZATION(ShadingBins);
ROCKS_CHECK_POLYTE_VISUALIZATION(MaterialCount);
ROCKS_CHECK_POLYTE_VISUALIZATION(Overdraw);
ROCKS_CHECK_POLYTE_VISUALIZATION(Overview);
ROCKS_CHECK_POLYTE_VISUALIZATION(Fallback);
ROCKS_CHECK_POLYTE_VISUALIZATION(AssemblyParts);
#undef ROCKS_CHECK_POLYTE_VISUALIZATION

namespace polyte_visualize {

TraceScopeName PassName("Renderer.PolyteVisualize");

graphics::PipelineBindingNames BindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = PolyteSceneName;
    names.bufferViews[1] = PolytePagesName;
    names.bufferViews[2] = PolyteSectionsName;
    names.bufferViews[3] = PolyteVisibleReadName;
    names.bufferViews[4] = PolyteAttachmentsName;
    return names;
}

// 그린 것이 없는 view가 묶는 빈 자원들과, 있는 view의 자원들이다. 빈 것은 셰이더가 읽지 않는다.
Result<void> BindClusters(RenderGraph& graph, const PolyteVisualizeInputs& inputs,
                          PolyteVisualizeParameters& parameters) noexcept {
    if (!inputs.drawn->IsEmpty()) {
        radia_lighting::GraphViews views(graph);
        parameters.polyteScene.view = inputs.drawn->culled.scene;
        parameters.polytePages.view = inputs.pages;
        parameters.polyteSections.view = inputs.sections;
        parameters.polyteVisibleRead.view = views.Read(inputs.drawn->culled.visible);
        parameters.polyteAttachments.view = inputs.drawn->culled.attachments;
        return views.Status();
    }

    constexpr shader::ShaderFloat4 NoScene{};
    constexpr uint32 NoSection = 0;
    const auto scene =
        UploadFloat4Buffer(graph, Span<const shader::ShaderFloat4>(&NoScene, 1), "PolyteNoScene");
    const auto sections =
        UploadUintBuffer(graph, Span<const uint32>(&NoSection, 1), "PolyteNoSections");
    const auto words =
        engine_compute::UploadRawBuffer(graph, Span<const uint8>(), "PolyteVisualizeNoClusters");
    if (!scene || !sections || !words) {
        return Result<void>::Failure(!scene      ? scene.Error()
                                     : !sections ? sections.Error()
                                                 : words.Error());
    }

    parameters.polyteScene.view = scene.Value();
    parameters.polytePages.view = words.Value();
    parameters.polyteSections.view = sections.Value();
    parameters.polyteVisibleRead.view = words.Value();
    parameters.polyteAttachments.view = scene.Value();
    return Result<void>::Success();
}

Result<GraphTextureView> VisibilityOf(RenderGraph& graph, const PolyteViewOutput& drawn) noexcept {
    const auto texture = drawn.IsEmpty()
                             ? post_pass::AddEmptyTexture(graph, 1, graphics::PixelFormat::R64Uint,
                                                          "PolyteVisualizeEmpty")
                             : Result<GraphTexture>::Success(drawn.visibility.texture);
    return texture ? graph.CreateTextureView(texture.Value(), graphics::TextureViewDesc{})
                   : Result<GraphTextureView>::Failure(texture.Error());
}

bool IsComplete(const PolyteVisualizeInputs& inputs) noexcept {
    const auto positive = [](IntVec2 size) noexcept { return size.x > 0 && size.y > 0; };
    const bool drawn =
        inputs.drawn != nullptr &&
        (inputs.drawn->IsEmpty() || (!inputs.pages.IsNull() && !inputs.sections.IsNull()));
    return inputs.mode != PolyteVisualization::None && drawn && inputs.view != nullptr &&
           !inputs.sceneDepth.IsNull() && !inputs.color.IsNull() && !inputs.target.IsNull() &&
           positive(inputs.renderSize) && positive(inputs.targetSize) &&
           inputs.depthOrigin.x >= 0 && inputs.depthOrigin.y >= 0;
}

} // namespace polyte_visualize

PolyteVisualizeConstants
MakePolyteVisualizeConstants(const PolyteVisualizeInputs& inputs) noexcept {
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

PolyteVisualizeGpu::PolyteVisualizeGpu(Allocator& allocator) noexcept
    : allocator_(&allocator), overdraw_(allocator), fallback_(allocator) {
}

Result<void> PolyteVisualizeGpu::Open(ShaderSet& shaders) noexcept {
    auto vertex = shaders.FindEntry(FullscreenTriangleVertexType.hash, shader::NoVertexInputType);
    if (!vertex) {
        return Result<void>::Failure(vertex.Error());
    }

    if (auto opened = overdraw_.Open(shaders); !opened) {
        return opened;
    }

    if (auto opened = fallback_.Open(shaders); !opened) {
        return opened;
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
    const bool counts = !inputs.drawn->IsEmpty() && (inputs.mode == PolyteVisualization::Overdraw ||
                                                     inputs.mode == PolyteVisualization::Overview);
    const auto overdraw =
        counts ? overdraw_.AddPass(frame, *inputs.drawn, inputs.pages, inputs.sections)
               : post_pass::AddEmptyTexture(graph, 1, graphics::PixelFormat::R32Float,
                                            "PolyteNoOverdraw");
    const auto visibility = polyte_visualize::VisibilityOf(graph, *inputs.drawn);
    auto failures = graph.Arena().TryNew<uint32>(0u);
    auto* parameters = graph.AllocateParameters<PolyteVisualizeParameters>();
    if (!overdraw || !visibility || !failures || parameters == nullptr) {
        return Result<void>::Failure(!overdraw     ? overdraw.Error()
                                     : !visibility ? visibility.Error()
                                                   : ErrorCode::OutOfMemory);
    }

    if (auto bound = polyte_visualize::BindClusters(graph, inputs, *parameters); !bound) {
        return bound;
    }

    parameters->polyteVisibilityRead.view = visibility.Value();
    parameters->polyteOverdraw.texture = overdraw.Value();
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
    const PolyteVisualizeConstants constants = MakePolyteVisualizeConstants(inputs);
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
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    return inputs.mode == PolyteVisualization::Fallback && inputs.fallbacks != nullptr
               ? fallback_.AddPass(frame, inputs, visibility.Value())
               : Result<void>::Success();
}

} // namespace rocks::render
