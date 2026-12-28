#include <Renderer/PolyteOverdrawGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <Graphics/PipelineState.h>
#include <Platform/Atomics.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/PolyteViewGpu.h>
#include <Renderer/RendererLog.h>
#include <Renderer/SceneGpuFrame.h>
#include <RendererShaders/PolyteShaderParameters.h>
#include <RendererShaders/PolyteShaderParameters.shaderparams.h>
#include <RendererShaders/PolyteShaderTypes.h>
#include <Shared/PolyteVisibilityLayout.h>

#include "PostPassHelpers.h"
#include "RadiaLightingPasses.h"

namespace rocks::render {

namespace polyte_overdraw {

TraceScopeName PassName("Renderer.PolyteOverdraw");

constexpr graphics::PixelFormat CountFormat = graphics::PixelFormat::R16Float;

graphics::PipelineBindingNames BindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = PolyteSceneName;
    names.bufferViews[1] = PolyteViewsName;
    names.bufferViews[2] = PolytePagesName;
    names.bufferViews[3] = PolyteSectionsName;
    names.bufferViews[4] = PolyteStateReadName;
    names.bufferViews[5] = PolyteVisibleReadName;
    names.bufferViews[6] = PolyteInstanceCustomDataName;
    names.bufferViews[7] = PolyteSkinName;
    return names;
}

struct DrawRecord {
    const ShaderResourceMap* map = nullptr;
    const PolyteRasterParameters* parameters = nullptr;
    graphics::PipelineHandle pipeline;
    PolyteRasterConstants constants{};
    GraphBuffer arguments;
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
            Log::Error(LogRenderer, "The Polyte overdraw pass could not bind its resources; its "
                                    "visualization is empty");
        }

        return;
    }

    commands.DrawIndirect(pass.Buffer(record.arguments),
                          polyte_layout::PolyteRasterEveryDrawOffset);
}

// 삼각형마다 1을 더한다. 버리는 쪽은 섹션마다 PS가 정한다.
GraphicsPipelineRequest PipelineOf(const SceneGpuFrame& frame, uint32 vertexEntry,
                                   uint32 pixelEntry) noexcept {
    GraphicsPipelineRequest request;
    request.set = &frame.shaders;
    request.vertexEntry = vertexEntry;
    request.pixelEntry = pixelEntry;
    graphics::PipelineDesc& state = request.state;
    state.topology = graphics::PrimitiveTopology::TriangleList;
    state.colorTargetCount = 1;
    state.colorFormats[0] = CountFormat;
    state.blend[0].enable = true;
    state.blend[0].destinationColor = graphics::BlendFactor::One;
    state.blend[0].destinationAlpha = graphics::BlendFactor::One;
    state.raster.cullMode = graphics::CullMode::None;
    state.drawConstantBytes = sizeof(PolyteRasterConstants);
    state.bindings = BindingNames();
    return request;
}

} // namespace polyte_overdraw

PolyteOverdrawGpu::PolyteOverdrawGpu(Allocator& allocator) noexcept : allocator_(&allocator) {
}

Result<void> PolyteOverdrawGpu::Open(ShaderSet& shaders) noexcept {
    auto vertex = shaders.FindEntry(PolyteOverdrawVertexType.hash, shader::NoVertexInputType, 0);
    if (!vertex) {
        return Result<void>::Failure(vertex.Error());
    }

    if (auto opened = arguments_.Open(*allocator_, shaders); !opened) {
        return opened;
    }

    auto pass = post_pass::OpenPass(*allocator_, shaders, PolyteOverdrawPixelType, 0,
                                    shader::ShaderParameterLayoutOf<PolyteRasterParameters>(),
                                    polyte_overdraw::BindingNames(), vertex.Value());
    if (!pass) {
        return Result<void>::Failure(pass.Error());
    }

    shader_ = Move(pass.Value());
    vertexEntry_ = vertex.Value();
    return Result<void>::Success();
}

Result<GraphTexture> PolyteOverdrawGpu::AddPass(const SceneGpuFrame& frame,
                                                const PolyteViewOutput& drawn,
                                                GraphBufferView pages,
                                                GraphBufferView sections) const noexcept {
    using Out = Result<GraphTexture>;
    if (!IsOpen() || drawn.IsEmpty() || pages.IsNull() || sections.IsNull()) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    auto pipeline =
        frame.cache.FindOrCreate(polyte_overdraw::PipelineOf(frame, vertexEntry_, shader_.entry));
    if (!pipeline) {
        Log::Error(LogRenderer, "The Polyte overdraw pipeline could not be created: {Error}",
                   ErrorCodeName(pipeline.Error()));
        return Out::Failure(pipeline.Error());
    }

    RenderGraph& graph = frame.graph;
    const IntVec2 size = drawn.visibility.size;
    const auto arguments = arguments_.AddArguments(frame, drawn.culled);
    auto target = post_pass::CreateTexture(graph, size, 1, polyte_overdraw::CountFormat,
                                           "PolyteOverdraw", true);
    auto failures = graph.Arena().TryNew<uint32>(0u);
    auto* parameters = graph.AllocateParameters<PolyteRasterParameters>();
    if (!arguments || !target || !failures || parameters == nullptr) {
        return Out::Failure(!arguments ? arguments.Error()
                            : !target  ? target.Error()
                                       : ErrorCode::OutOfMemory);
    }

    radia_lighting::GraphViews views(graph);
    parameters->polyteScene.view = drawn.culled.scene;
    parameters->polyteSkin.view = drawn.culled.skin;
    parameters->polyteInstanceCustomData.view = drawn.culled.instanceCustomData;
    parameters->polyteViews.view = drawn.culled.views;
    parameters->polytePages.view = pages;
    parameters->polyteSections.view = sections;
    parameters->polyteStateRead.view = views.Read(drawn.culled.state);
    parameters->polyteVisibleRead.view = views.Read(drawn.culled.visible);
    if (auto made = views.Status(); !made) {
        return Out::Failure(made.Error());
    }

    polyte_overdraw::DrawRecord record;
    record.map = shader_.map.Get();
    record.parameters = parameters;
    record.pipeline = pipeline.Value();
    record.constants.polyteRasterSize =
        shader::ShaderUint4{static_cast<uint32>(size.x), static_cast<uint32>(size.y),
                            drawn.culled.capacity.visible, 0u};
    record.arguments = arguments.Value();
    record.size = size;
    record.failures = failures.Value();

    GraphPassAccesses accesses(graph);
    GraphColorTarget color;
    color.texture = target.Value();
    accesses.ColorTarget(color).Buffer(record.arguments, graphics::ResourceAccess::IndirectArgs);
    if (auto collected = CollectGraphPassAccesses(
            accesses, GraphPassKind::Raster,
            shader::ShaderParameterLayoutOf<PolyteRasterParameters>(), parameters, record.map);
        !collected) {
        return Out::Failure(collected.Error());
    }

    auto added = graph.AddPass(
        polyte_overdraw::PassName, GraphPassKind::Raster, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept { polyte_overdraw::Execute(pass, record); });
    return added ? Out::Success(target.Value()) : Out::Failure(added.Error());
}

} // namespace rocks::render
