#include <Renderer/PolyteShadingGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <Graphics/PipelineState.h>
#include <Platform/Atomics.h>
#include <RenderBase/ComputeDispatch.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/FullscreenPass.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/InstanceCullingGpu.h>
#include <Renderer/PolyteGpu.h>
#include <Renderer/PolyteViewGpu.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/RendererLog.h>
#include <Renderer/SceneGpuFrame.h>
#include <RendererShaders/PolyteShaderParameters.h>
#include <RendererShaders/PolyteShaderParameters.shaderparams.h>
#include <RendererShaders/PolyteShaderTypes.h>
#include <Shared/PolyteShadingLayout.h>

#include "EngineComputeDispatch.h"
#include "PostPassHelpers.h"
#include "RadiaLightingPasses.h"

namespace rocks::render {

namespace polyte_shading {

namespace layout = polyte_layout;

TraceScopeName MaterialDepthPassName("Renderer.PolyteMaterialDepth");
TraceScopeName StencilPassName("Renderer.PolyteShadingStencil");
TraceScopeName ClearPassName("Renderer.PolyteBinClear");
TraceScopeName CountPassName("Renderer.PolyteTileCount");
TraceScopeName ArgumentsPassName("Renderer.PolyteTileArgs");
TraceScopeName ListPassName("Renderer.PolyteTileList");

static_assert(layout::PolyteBinArgumentWords * sizeof(uint32) ==
              sizeof(graphics::DrawIndirectArguments));

graphics::PipelineBindingNames BindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = PolyteSceneName;
    names.bufferViews[1] = PolytePagesName;
    names.bufferViews[2] = PolyteSectionsName;
    names.bufferViews[3] = PolyteVisibleReadName;
    names.bufferViews[4] = PolyteBinFlagsName;
    names.writableBuffers[0] = PolyteBinStateName;
    names.writableBuffers[1] = PolyteBinArgumentsName;
    names.writableBuffers[2] = PolyteTileListName;
    return names;
}

struct FullscreenRecord {
    const ShaderResourceMap* map = nullptr;
    const PolyteShadingParameters* parameters = nullptr;
    graphics::PipelineHandle pipeline;
    PolyteShadingConstants constants{};
    IntVec2 origin;
    IntVec2 size;
    uint32* failures = nullptr;
    const char* label = "";
};

void Execute(GraphPassContext& pass, const FullscreenRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    commands.SetPipeline(record.pipeline);
    commands.SetViewport(post_pass::RectViewport(record.origin, record.size));
    commands.SetScissor(post_pass::RectScissor(record.origin, record.size));
    // 스텐실을 쓰지 않는 파이프라인에서는 뜻이 없다.
    commands.SetStencilReference(RendererStencilReceiveDecal);
    if (!pass.SetParameters(*record.map, record.parameters).IsOk() ||
        !commands.SetDrawConstants(graphics::DrawConstantBytes(record.constants)).IsOk()) {
        if (platform::AtomicFetchAdd(record.failures, 1u) == 0) {
            Log::Error(LogRenderer,
                       "The Polyte {Pass} pass could not bind its resources; Polyte meshes are "
                       "shaded wrongly",
                       record.label);
        }

        return;
    }

    DrawFullscreenTriangle(commands);
}

// 두 전체 화면 pass가 다른 것이다.
struct FullscreenPass {
    const PostShaderPass* shader = nullptr;
    TraceScopeName* name = nullptr;
    const char* label = "";
    GraphDepthTarget target;
    graphics::PixelFormat format = graphics::PixelFormat::Unknown;
    graphics::DepthStencilState state;
};

Result<void> AddFullscreen(const SceneGpuFrame& frame, const FullscreenPass& pass,
                           const PolyteExportDepth& depth, IntVec2 size,
                           const PolyteShadingParameters* parameters,
                           const PolyteShadingConstants& constants) noexcept {
    auto request = FullscreenPipelineRequest(frame.shaders, pass.shader->entry,
                                             graphics::PixelFormat::Unknown);
    if (!request) {
        return Result<void>::Failure(request.Error());
    }

    GraphicsPipelineRequest pipeline = request.Value();
    pipeline.state.colorTargetCount = 0;
    pipeline.state.depthFormat = pass.format;
    pipeline.state.depthStencil = pass.state;
    pipeline.state.drawConstantBytes = sizeof(PolyteShadingConstants);
    pipeline.state.bindings = BindingNames();
    auto handle = frame.cache.FindOrCreate(pipeline);
    if (!handle) {
        Log::Error(LogRenderer, "The Polyte {Pass} pipeline could not be created: {Error}",
                   pass.label, ErrorCodeName(handle.Error()));
        return Result<void>::Failure(handle.Error());
    }

    RenderGraph& graph = frame.graph;
    auto failures = graph.Arena().TryNew<uint32>(0u);
    if (!failures) {
        return Result<void>::Failure(failures.Error());
    }

    FullscreenRecord record;
    record.map = pass.shader->map.Get();
    record.parameters = parameters;
    record.pipeline = handle.Value();
    record.constants = constants;
    record.origin = depth.origin;
    record.size = size;
    record.failures = failures.Value();
    record.label = pass.label;

    GraphPassAccesses accesses(graph);
    accesses.DepthTarget(pass.target);
    if (auto collected = CollectGraphPassAccesses(
            accesses, GraphPassKind::Raster,
            shader::ShaderParameterLayoutOf<PolyteShadingParameters>(), parameters, record.map);
        !collected) {
        return collected;
    }

    auto added =
        graph.AddPass(*pass.name, GraphPassKind::Raster, GraphPassFlags::None, accesses,
                      [record](GraphPassContext& context) noexcept { Execute(context, record); });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

FullscreenPass MaterialDepthPass(const PostShaderPass& shader, GraphTexture target) noexcept {
    FullscreenPass pass;
    pass.shader = &shader;
    pass.name = &MaterialDepthPassName;
    pass.label = "material depth";
    pass.target.texture = target;
    pass.format = PolyteMaterialDepthFormat;
    pass.state.depthTest = true;
    pass.state.depthWrite = true;
    pass.state.depthCompare = graphics::CompareFunction::Always;
    return pass;
}

// 보통 메시의 base pass가 쓰는 비트와 같다.
FullscreenPass StencilPass(const PostShaderPass& shader, const PolyteExportDepth& depth) noexcept {
    FullscreenPass pass;
    pass.shader = &shader;
    pass.name = &StencilPassName;
    pass.label = "shading stencil";
    pass.target.texture = depth.texture;
    pass.target.depthLoad = GraphLoadAction::Load;
    pass.target.stencilLoad = GraphLoadAction::Load;
    pass.format = depth.format;
    pass.state.depthTest = false;
    pass.state.depthWrite = false;
    pass.state.stencilTest = true;
    pass.state.stencilWriteMask = RendererStencilReceiveDecal;
    graphics::StencilFace face;
    face.compare = graphics::CompareFunction::Always;
    face.pass = graphics::StencilOperation::Replace;
    pass.state.front = face;
    pass.state.back = face;
    return pass;
}

bool IsComplete(const PolyteShadingInputs& inputs) noexcept {
    return inputs.meshes != nullptr && !inputs.sections.IsNull() && inputs.depth != nullptr &&
           !inputs.depth->texture.IsNull() && inputs.depth->origin.x >= 0 &&
           inputs.depth->origin.y >= 0 &&
           inputs.depth->origin.x + inputs.drawn->visibility.size.x <= inputs.bufferSize.x &&
           inputs.depth->origin.y + inputs.drawn->visibility.size.y <= inputs.bufferSize.y;
}

// 셰이딩할 bin의 플래그를 올린다. decal을 받는 bin이 없으면 null이다.
Result<GraphBufferView> UploadBinFlags(RenderGraph& graph, Allocator& allocator,
                                       Span<const PolyteShadingBin> bins) noexcept {
    using Out = Result<GraphBufferView>;
    Array<uint32> flags(allocator);
    if (auto resized = flags.TryResize(usize{bins[bins.Size() - 1].number} + 1); !resized) {
        return Out::Failure(resized.Error());
    }

    bool any = false;
    for (const PolyteShadingBin& bin : bins) {
        flags[bin.number] = bin.key.state.receivesDecals ? layout::PolyteBinReceivesDecals : 0u;
        any = any || bin.key.state.receivesDecals;
    }

    return any ? UploadUintBuffer(graph, flags.View(), "PolyteBinFlags")
               : Out::Success(GraphBufferView{});
}

} // namespace polyte_shading

PolyteShadingGpu::PolyteShadingGpu(Allocator& allocator) noexcept : allocator_(&allocator) {
}

Result<void> PolyteShadingGpu::Open(ShaderSet& shaders) noexcept {
    auto vertex = shaders.FindEntry(FullscreenTriangleVertexType.hash, shader::NoVertexInputType);
    if (!vertex) {
        return Result<void>::Failure(vertex.Error());
    }

    Shaders opened;
    struct Request {
        const shader::ShaderTypeName* type;
        PostShaderPass* pass;
        uint32 vertexEntry = NoShaderSetEntry;
    };

    const Request requests[] = {
        {&PolyteMaterialDepthPixelType, &opened.materialDepth, vertex.Value()},
        {&PolyteShadingStencilPixelType, &opened.stencil, vertex.Value()},
        {&PolyteTileCountComputeType, &opened.count},
        {&PolyteTileArgsComputeType, &opened.arguments},
        {&PolyteTileListComputeType, &opened.list}};
    for (const Request& request : requests) {
        auto pass = post_pass::OpenPass(*allocator_, shaders, *request.type, 0,
                                        shader::ShaderParameterLayoutOf<PolyteShadingParameters>(),
                                        polyte_shading::BindingNames(), request.vertexEntry);
        if (!pass) {
            return Result<void>::Failure(pass.Error());
        }

        *request.pass = Move(pass.Value());
    }

    shaders_ = Move(opened);
    return Result<void>::Success();
}

uint64 PolyteShadingGpu::ArgumentOffset(uint32 bin) noexcept {
    return uint64{bin} * sizeof(graphics::DrawIndirectArguments);
}

Result<PolyteShadingOutput>
PolyteShadingGpu::AddTiles(const SceneGpuFrame& frame,
                           const PolyteShadingInputs& inputs) const noexcept {
    using Out = Result<PolyteShadingOutput>;
    if (!IsOpen() || inputs.drawn == nullptr) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    if (inputs.drawn->IsEmpty() || inputs.bins.IsEmpty()) {
        return Out::Success(PolyteShadingOutput{});
    }

    if (!polyte_shading::IsComplete(inputs)) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    RenderGraph& graph = frame.graph;
    const IntVec2 size = inputs.drawn->visibility.size;
    const uint32 binLimit = inputs.bins[inputs.bins.Size() - 1].number + 1;
    const ComputeGroupCount tiles = post_pass::GroupsOf(size);
    static_assert(polyte_layout::PolyteShadingTileSize == post_pass::GroupSide);
    // 타일 하나에 든 bin은 많아야 픽셀 수이고, bin 하나의 타일은 많아야 모든 타일이다.
    const uint64 listWords =
        math::Min(static_cast<uint64>(size.x) * static_cast<uint64>(size.y),
                  uint64{tiles.x} * tiles.y * static_cast<uint64>(inputs.bins.Size()));

    graphics::TextureDesc depthDesc;
    depthDesc.width = static_cast<uint32>(inputs.bufferSize.x);
    depthDesc.height = static_cast<uint32>(inputs.bufferSize.y);
    depthDesc.format = PolyteMaterialDepthFormat;
    depthDesc.usage = graphics::TextureUsage::DepthStencil;
    auto materialDepth = graph.CreateTexture(depthDesc, "PolyteMaterialDepth");
    auto state = radia_lighting::CreateRawBuffer(
        graph, uint64{binLimit} * polyte_layout::PolyteBinStateWords, "PolyteBinState");
    auto arguments = radia_lighting::CreateRawBuffer(
        graph, uint64{binLimit} * polyte_layout::PolyteBinArgumentWords, "PolyteBinArguments",
        true);
    auto list = radia_lighting::CreateRawBuffer(graph, listWords, "PolyteTileList");
    auto visibility =
        graph.CreateTextureView(inputs.drawn->visibility.texture, graphics::TextureViewDesc{});
    auto flags = polyte_shading::UploadBinFlags(graph, *allocator_, inputs.bins);
    const ErrorCode errors[] = {materialDepth.Error(), state.Error(),      arguments.Error(),
                                list.Error(),          visibility.Error(), flags.Error()};
    for (const ErrorCode error : errors) {
        if (error != ErrorCode::None) {
            return Out::Failure(error);
        }
    }

    auto* resolve = graph.AllocateParameters<PolyteShadingParameters>();
    auto* bin = graph.AllocateParameters<PolyteShadingParameters>();
    if (resolve == nullptr || bin == nullptr) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    radia_lighting::GraphViews views(graph);
    resolve->polyteScene.view = inputs.drawn->culled.scene;
    resolve->polytePages.view = inputs.meshes->pages;
    resolve->polyteSections.view = inputs.sections;
    resolve->polyteVisibleRead.view = views.Read(inputs.drawn->culled.visible);
    resolve->polyteVisibilityRead.view = visibility.Value();
    resolve->polyteSceneDepth.texture = inputs.depth->texture;
    bin->polyteBinFlags.view = flags.Value();
    bin->polyteMaterialDepth.texture = materialDepth.Value();
    bin->polyteBinState.view = views.Write(state.Value());
    bin->polyteBinArguments.view = views.Write(arguments.Value());
    bin->polyteTileList.view = views.Write(list.Value());
    if (auto made = views.Status(); !made) {
        return Out::Failure(made.Error());
    }

    PolyteShadingConstants constants{};
    constants.polyteShadingRect = shader::ShaderUint4{
        static_cast<uint32>(inputs.depth->origin.x), static_cast<uint32>(inputs.depth->origin.y),
        static_cast<uint32>(size.x), static_cast<uint32>(size.y)};
    constants.polyteShadingBins = shader::ShaderUint4{binLimit, 0u, 0u, 0u};
    const auto dispatch = [&](const PostShaderPass& pass, ComputeGroupCount groups,
                              TraceScopeName& name) noexcept {
        return engine_compute::AddDispatch(graph, frame.cache, frame.shaders, pass.entry, *pass.map,
                                           polyte_shading::BindingNames(), bin, constants,
                                           GraphTextureView{}, groups, name);
    };

    auto added = polyte_shading::AddFullscreen(
        frame, polyte_shading::MaterialDepthPass(shaders_.materialDepth, materialDepth.Value()),
        *inputs.depth, size, resolve, constants);
    if (added) {
        added = engine_compute::AddRawClear(
            graph, Span<const GraphBufferView>(&bin->polyteBinState.view, 1), 0u,
            polyte_shading::ClearPassName, "Polyte shading bins");
    }

    if (added) {
        added = dispatch(shaders_.count, tiles, polyte_shading::CountPassName);
    }

    if (added) {
        added = dispatch(shaders_.arguments,
                         WrapGroupCount(GroupsFor(binLimit, polyte_layout::PolyteBinArgsGroupSize)),
                         polyte_shading::ArgumentsPassName);
    }

    if (added) {
        added = dispatch(shaders_.list, tiles, polyte_shading::ListPassName);
    }

    if (added && !flags.Value().IsNull()) {
        added = polyte_shading::AddFullscreen(
            frame, polyte_shading::StencilPass(shaders_.stencil, *inputs.depth), *inputs.depth,
            size, bin, constants);
    }

    if (!added) {
        return Out::Failure(added.Error());
    }

    return Out::Success(
        PolyteShadingOutput{materialDepth.Value(), state.Value(), list.Value(), arguments.Value()});
}

} // namespace rocks::render
