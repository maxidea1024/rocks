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
    names.bufferViews[8] = PolyteAttachmentsName;
    return names;
}

// 삼각형이나 voxel의 그리기 하나다. map이 null이면 없다.
struct OverdrawKind {
    const ShaderResourceMap* map = nullptr;
    graphics::PipelineHandle pipeline;
    uint64 argumentOffset = 0;
};

struct DrawRecord {
    OverdrawKind kinds[2];
    const PolyteRasterParameters* parameters = nullptr;
    PolyteRasterConstants constants{};
    GraphBuffer arguments;
    IntVec2 size;
    uint32* failures = nullptr;
};

void Execute(GraphPassContext& pass, const DrawRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    commands.SetViewport(post_pass::RectViewport(IntVec2(0, 0), record.size));
    commands.SetScissor(post_pass::RectScissor(IntVec2(0, 0), record.size));
    for (const OverdrawKind& kind : record.kinds) {
        if (kind.map == nullptr) {
            continue;
        }

        commands.SetPipeline(kind.pipeline);
        if (!pass.SetParameters(*kind.map, record.parameters).IsOk() ||
            !commands.SetDrawConstants(graphics::DrawConstantBytes(record.constants)).IsOk()) {
            if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
                Log::Error(LogRenderer, "The Polyte overdraw pass could not bind its resources; "
                                        "its visualization is incomplete");
            }

            continue;
        }

        commands.DrawIndirect(pass.Buffer(record.arguments), kind.argumentOffset);
    }
}

// 삼각형과 brick마다 1을 더한다. 버리는 쪽은 섹션마다 PS가 정한다.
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
    if (auto opened = arguments_.Open(*allocator_, shaders); !opened) {
        return opened;
    }

    const auto open = [&](const shader::ShaderTypeName& vertexType,
                          const shader::ShaderTypeName& pixelType, uint32& vertexEntry,
                          PostShaderPass& out) noexcept {
        auto vertex = shaders.FindEntry(vertexType.hash, shader::NoVertexInputType, 0);
        if (!vertex) {
            return Result<void>::Failure(vertex.Error());
        }

        auto pass = post_pass::OpenPass(*allocator_, shaders, pixelType, 0,
                                        shader::ShaderParameterLayoutOf<PolyteRasterParameters>(),
                                        polyte_overdraw::BindingNames(), vertex.Value());
        if (!pass) {
            return Result<void>::Failure(pass.Error());
        }

        out = Move(pass.Value());
        vertexEntry = vertex.Value();
        return Result<void>::Success();
    };
    // shader_가 열렸는지로 판단하므로 마지막에 연다.
    if (auto opened = open(PolyteOverdrawVoxelVertexType, PolyteOverdrawVoxelPixelType,
                           voxelVertexEntry_, voxelShader_);
        !opened) {
        return opened;
    }

    return open(PolyteOverdrawVertexType, PolyteOverdrawPixelType, vertexEntry_, shader_);
}

Result<GraphTexture> PolyteOverdrawGpu::AddPass(const SceneGpuFrame& frame,
                                                const PolyteViewOutput& drawn,
                                                GraphBufferView pages,
                                                GraphBufferView sections) const noexcept {
    using Out = Result<GraphTexture>;
    if (!IsOpen() || drawn.IsEmpty() || pages.IsNull() || sections.IsNull()) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    polyte_overdraw::DrawRecord record;
    const auto addKind = [&](polyte_overdraw::OverdrawKind& kind, uint32 vertexEntry,
                             const PostShaderPass& shader, uint64 argumentOffset) noexcept {
        auto pipeline =
            frame.cache.FindOrCreate(polyte_overdraw::PipelineOf(frame, vertexEntry, shader.entry));
        if (!pipeline) {
            Log::Error(LogRenderer, "The Polyte overdraw pipeline could not be created: {Error}",
                       ErrorCodeName(pipeline.Error()));
            return Result<void>::Failure(pipeline.Error());
        }

        kind = {shader.map.Get(), pipeline.Value(), argumentOffset};
        return Result<void>::Success();
    };
    auto added =
        addKind(record.kinds[0], vertexEntry_, shader_, polyte_layout::PolyteRasterEveryDrawOffset);
    if (added && drawn.culled.hasVoxels) {
        added = addKind(record.kinds[1], voxelVertexEntry_, voxelShader_,
                        polyte_layout::PolyteRasterEveryVoxelDrawOffset);
    }

    if (!added) {
        return Out::Failure(added.Error());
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
    parameters->polyteAttachments.view = drawn.culled.attachments;
    parameters->polyteInstanceCustomData.view = drawn.culled.instanceCustomData;
    parameters->polyteViews.view = drawn.culled.views;
    parameters->polytePages.view = pages;
    parameters->polyteSections.view = sections;
    parameters->polyteStateRead.view = views.Read(drawn.culled.state);
    parameters->polyteVisibleRead.view = views.Read(drawn.culled.visible);
    if (auto made = views.Status(); !made) {
        return Out::Failure(made.Error());
    }

    record.parameters = parameters;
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
    if (auto collected =
            CollectGraphPassAccesses(accesses, GraphPassKind::Raster,
                                     shader::ShaderParameterLayoutOf<PolyteRasterParameters>(),
                                     parameters, record.kinds[0].map);
        !collected) {
        return Out::Failure(collected.Error());
    }

    auto pass =
        graph.AddPass(polyte_overdraw::PassName, GraphPassKind::Raster, GraphPassFlags::None,
                      accesses, [record](GraphPassContext& context) noexcept {
                          polyte_overdraw::Execute(context, record);
                      });
    return pass ? Out::Success(target.Value()) : Out::Failure(pass.Error());
}

} // namespace rocks::render
