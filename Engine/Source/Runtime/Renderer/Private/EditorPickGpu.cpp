#include <Renderer/EditorPickGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <RenderBase/ComputeDispatch.h>
#include <RenderBase/EngineShaderTypes.h>
#include <RenderBase/FullscreenPass.h>
#include <RenderBase/RenderNotices.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <Shared/EditorPickLayout.h>

// 편집 picking 모음 pass·선택 외곽선 합성 pass다(Docs/Design/Renderer 49.4·49.5절 SP-RN2).
namespace rocks::render {

namespace {

TraceScopeName EditorPickPassName("Renderer.EditorPick");
TraceScopeName SelectionOutlinePassName("Renderer.SelectionOutline");

// 모음 CS 스레드 수(EditorPick.rsf numthreads — 1차원)다.
constexpr uint32 EditorPickThreads = EditorPickCompactGroupSize;

// 자원 이름(EditorPickParameters 멤버 — HLSL 이름)이다.
constexpr char InstanceIdsName[] = "editorPickInstanceIds";
constexpr char SeenName[] = "editorPickSeen";
constexpr char GroupCountsName[] = "editorPickGroupCounts";
constexpr char ResultName[] = "editorPickResult";

constexpr const char* EditorPickStepLabels[EditorPickStepCount] = {
    "point", "rect clear", "rect mark", "rect count", "rect scan", "rect write", "reject"};

// 쓰기 자원 자리다. 쓰기 버퍼와 쓰기 텍스처는 같은 UAV 자리 공간이라(PipelineBindingNames — 겹치면
// pipeline 생성이 InvalidArgument) 단계마다 같은 고정 자리를 쓴다.
constexpr uint32 SeenSlot = 0;
constexpr uint32 GroupCountsSlot = 1;
constexpr uint32 ResultSlot = 2;

// 단계가 쓰는 이름 있는 자원이다(셰이더가 참조하는 것만).
graphics::PipelineBindingNames EditorPickBindingNames(EditorPickStep step) noexcept {
    graphics::PipelineBindingNames names;
    switch (step) {
    case EditorPickStep::Point:
        names.bufferViews[0] = InstanceIdsName;
        names.writableTextures[ResultSlot] = ResultName;
        break;
    case EditorPickStep::RectClear:
    case EditorPickStep::RectMark:
        names.writableBuffers[SeenSlot] = SeenName;
        break;
    case EditorPickStep::RectCount:
        names.bufferViews[0] = InstanceIdsName;
        names.writableBuffers[SeenSlot] = SeenName;
        names.writableBuffers[GroupCountsSlot] = GroupCountsName;
        break;
    case EditorPickStep::RectScan:
        names.writableBuffers[GroupCountsSlot] = GroupCountsName;
        names.writableTextures[ResultSlot] = ResultName;
        break;
    case EditorPickStep::RectWrite:
        names.bufferViews[0] = InstanceIdsName;
        names.writableBuffers[SeenSlot] = SeenName;
        names.writableBuffers[GroupCountsSlot] = GroupCountsName;
        names.writableTextures[ResultSlot] = ResultName;
        break;
    case EditorPickStep::Reject:
        names.writableTextures[ResultSlot] = ResultName;
        break;
    }

    return names;
}

// pass 람다가 값으로 잡는 기록이다.
struct EditorPickRecord {
    const ShaderResourceMap* resourceMap = nullptr;
    const EditorPickParameters* parameters = nullptr;
    graphics::PipelineHandle pipeline;
    EditorPickConstants constants{};
    ComputeGroupCount groups;
    EditorPickStep step = EditorPickStep::Point;
};

void ExecuteEditorPick(GraphPassContext& pass, const EditorPickRecord& record) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    commands.SetPipeline(record.pipeline);
    if (!pass.SetParameters(*record.resourceMap, record.parameters).IsOk() ||
        !commands.SetDrawConstants(graphics::DrawConstantBytes(record.constants)).IsOk()) {
        // 요청마다 한 번이다(결과 머리가 없어 호스트 해석이 CorruptData로 실패한다).
        Log::Error(LogRenderer,
                   "Renderer editor pick {Step} could not bind its resources; the pick result is "
                   "undefined",
                   StringView(EditorPickStepLabels[static_cast<uint32>(record.step)]));
        return;
    }

    commands.Dispatch(record.groups.x, record.groups.y, record.groups.z);
}

Result<GraphBufferView> CreateUintView(RenderGraph& graph, GraphBuffer buffer,
                                       graphics::ViewAccess access) noexcept {
    graphics::BufferViewDesc desc;
    desc.format = graphics::PixelFormat::R32Uint;
    desc.access = access;
    return graph.CreateBufferView(buffer, desc);
}

Result<GraphBuffer> CreateEditorPickUintBuffer(RenderGraph& graph, uint32 count,
                                               const char* name) noexcept {
    graphics::BufferDesc desc;
    desc.size = static_cast<uint64>(count > 0 ? count : 1u) * sizeof(uint32);
    desc.usage = graphics::BufferUsage::ShaderRead | graphics::BufferUsage::ShaderWrite;
    return graph.CreateBuffer(desc, name);
}

// 스레드 count개의 감싼 1차원 dispatch다(0이면 group 하나 — 셰이더가 범위로 거른다).
ComputeGroupCount EditorPickGroups(uint32 count) noexcept {
    const uint32 groups = GroupsFor(count > 0 ? count : 1u, EditorPickThreads);
    return WrapGroupCount(groups);
}

} // namespace

Result<uint64> PostRejectedEditorPick(RenderLane& lane, Allocator& allocator,
                                      const EditorPickRequest& request, uint64 frame) noexcept {
    EditorPickResult result(allocator);
    result.request = request.request;
    result.view = request.view;
    result.kind = request.kind;
    result.frame = frame;
    result.status = EditorPickStatus::Rejected;
    Array<uint8> bytes(allocator);
    if (auto encoded = EncodeEditorPickResult(result, bytes); !encoded) {
        return Result<uint64>::Failure(encoded.Error());
    }

    auto blob = RenderBlob::TryCopy(allocator, Span<const uint8>(bytes.Data(), bytes.Size()));
    if (!blob) {
        return Result<uint64>::Failure(blob.Error());
    }

    return lane.PostReadbackResult(Move(blob.Value()), EditorPickReadbackTag);
}

Result<void> OpenEditorPick(Allocator& allocator, ShaderSet& shaders,
                            EditorPickShaders& out) noexcept {
    EditorPickShaders opened;
    const char* reason = nullptr;
    for (uint32 step = 0; step < EditorPickStepCount; ++step) {
        auto entry = shaders.FindEntry(EditorPickComputeType.hash, shader::NoVertexInputType, step);
        if (!entry) {
            return Result<void>::Failure(entry.Error());
        }

        const shader::ShaderBindingLayout* stages[] = {shaders.BindingLayout(entry.Value())};
        auto map = ShaderResourceMap::Build(
            allocator, shader::ShaderParameterLayoutOf<EditorPickParameters>(), stages,
            EditorPickBindingNames(static_cast<EditorPickStep>(step)), &reason);
        if (!map) {
            Log::Error(LogRenderer, "Renderer editor pick {Step} resource map failed: {Reason}",
                       StringView(EditorPickStepLabels[step]),
                       StringView(reason != nullptr ? reason : "no reason"));
            return Result<void>::Failure(map.Error());
        }

        auto owned = UniquePtr<ShaderResourceMap>::TryMake(allocator, Move(map.Value()));
        if (!owned) {
            return Result<void>::Failure(owned.Error());
        }

        opened.entries[step] = entry.Value();
        opened.resources[step] = Move(owned.Value());
    }

    out = Move(opened);
    return Result<void>::Success();
}

Result<GraphTexture> AddEditorPickPasses(RenderGraph& graph, PipelineCache& cache,
                                         ShaderSet& shaders, const EditorPickShaders& opened,
                                         const EditorPickPassInputs& inputs) noexcept {
    const EditorPickPlan* plan = inputs.plan;
    const bool accepted = plan != nullptr && plan->status == EditorPickStatus::Ok;
    if (plan == nullptr || !opened.IsOpen() ||
        (accepted && (inputs.hitProxyIds.IsNull() || inputs.hitProxySections.IsNull() ||
                      inputs.hitProxyDepth.IsNull() || inputs.instanceIds.IsNull()))) {
        return Result<GraphTexture>::Failure(ErrorCode::InvalidArgument);
    }

    if (inputs.elementIds > EditorPickMaxElementProxies) {
        return Result<GraphTexture>::Failure(ErrorCode::InvalidArgument);
    }

    // 사각형 가상 행(49.8절 SP-RN2c)이다: GPU Scene 행 다음에 요소 id k가 행 gpuRows + k − 1이다.
    const uint32 rows = inputs.gpuRows + inputs.elementIds;
    const uint32 capacity = EditorPickCapacity(*plan, inputs.gpuRows, inputs.elementIds);
    graphics::TextureDesc resultDesc;
    resultDesc.width = EditorPickResultWidth;
    resultDesc.height = EditorPickResultHeight(capacity);
    resultDesc.format = graphics::PixelFormat::RGBA8Unorm;
    resultDesc.usage = graphics::TextureUsage::RenderTarget | graphics::TextureUsage::Storage;
    auto result = graph.CreateTexture(resultDesc, "EditorPickResult");
    if (!result) {
        return Result<GraphTexture>::Failure(result.Error());
    }

    graphics::TextureViewDesc writeDesc;
    writeDesc.access = graphics::ViewAccess::ReadWrite;
    auto write = graph.CreateTextureView(result.Value(), writeDesc);
    if (!write) {
        return Result<GraphTexture>::Failure(write.Error());
    }

    // 사각형만 쓰는 버퍼다(행마다 본 표시, 행 group마다 수).
    const uint32 rowGroups = GroupsFor(rows, EditorPickThreads);
    const bool rect = accepted && plan->request.kind == EditorPickKind::Rect;
    GraphBufferView seen{};
    GraphBufferView groupCounts{};
    if (rect) {
        auto seenBuffer = CreateEditorPickUintBuffer(graph, rows, "EditorPickSeen");
        auto countsBuffer = CreateEditorPickUintBuffer(graph, rowGroups, "EditorPickGroupCounts");
        if (!seenBuffer || !countsBuffer) {
            return Result<GraphTexture>::Failure(!seenBuffer ? seenBuffer.Error()
                                                             : countsBuffer.Error());
        }

        auto seenView = CreateUintView(graph, seenBuffer.Value(), graphics::ViewAccess::ReadWrite);
        auto countsView =
            CreateUintView(graph, countsBuffer.Value(), graphics::ViewAccess::ReadWrite);
        if (!seenView || !countsView) {
            return Result<GraphTexture>::Failure(!seenView ? seenView.Error() : countsView.Error());
        }

        seen = seenView.Value();
        groupCounts = countsView.Value();
    }

    EditorPickParameters* parameters = graph.AllocateParameters<EditorPickParameters>();
    if (parameters == nullptr) {
        return Result<GraphTexture>::Failure(ErrorCode::OutOfMemory);
    }

    parameters->hitProxyIds.texture = inputs.hitProxyIds;
    parameters->hitProxyDepth.texture = inputs.hitProxyDepth;
    parameters->hitProxySections.texture = inputs.hitProxySections;
    parameters->editorPickInstanceIds.view = inputs.instanceIds;
    parameters->editorPickSeen.view = seen;
    parameters->editorPickGroupCounts.view = groupCounts;
    parameters->editorPickResult.view = write.Value();

    // 상수(모든 단계 공용)다.
    EditorPickConstants constants{};
    const EditorPickStatus status = accepted ? EditorPickStatus::Ok : EditorPickStatus::Rejected;
    constants.request = {static_cast<uint32>(plan->request.request & 0xFFFF'FFFFu),
                         static_cast<uint32>(plan->request.request >> 32),
                         plan->request.view.slot.index, plan->request.view.slot.generation};
    const EditorPickRegion region = accepted ? plan->region : EditorPickRegion{};
    constants.region = {static_cast<uint32>(region.origin.x), static_cast<uint32>(region.origin.y),
                        static_cast<uint32>(region.size.x), static_cast<uint32>(region.size.y)};
    constants.info = {static_cast<uint32>(plan->request.kind) | (static_cast<uint32>(status) << 8),
                      capacity, inputs.gpuRows, rowGroups};
    constants.clickPoint = {static_cast<uint32>(plan->request.point.x),
                            static_cast<uint32>(plan->request.point.y), 0u, 0u};
    constants.depthTransform = {inputs.depthTransform.x, inputs.depthTransform.y,
                                inputs.depthTransform.z, inputs.depthTransform.w};
    constants.frameElements = {static_cast<uint32>(inputs.frame & 0xFFFF'FFFFu),
                               static_cast<uint32>(inputs.frame >> 32), inputs.elementIds, rows};

    const uint32 pixels = static_cast<uint32>(region.size.x) * static_cast<uint32>(region.size.y);
    EditorPickStep steps[5] = {};
    uint32 stepCount = 0;
    if (!accepted) {
        steps[stepCount++] = EditorPickStep::Reject;
    } else if (!rect) {
        steps[stepCount++] = EditorPickStep::Point;
    } else {
        steps[stepCount++] = EditorPickStep::RectClear;
        steps[stepCount++] = EditorPickStep::RectMark;
        steps[stepCount++] = EditorPickStep::RectCount;
        steps[stepCount++] = EditorPickStep::RectScan;
        steps[stepCount++] = EditorPickStep::RectWrite;
    }

    for (uint32 index = 0; index < stepCount; ++index) {
        const EditorPickStep step = steps[index];
        const uint32 stepIndex = static_cast<uint32>(step);
        ComputePipelineRequest request;
        request.set = &shaders;
        request.computeEntry = opened.entries[stepIndex];
        request.state.bindings = EditorPickBindingNames(step);
        request.state.drawConstantBytes = sizeof(EditorPickConstants);
        auto pipeline = cache.FindOrCreate(request);
        if (!pipeline) {
            Log::Error(LogRenderer,
                       "Renderer editor pick {Step} pipeline could not be created: "
                       "{Error}",
                       StringView(EditorPickStepLabels[stepIndex]),
                       ErrorCodeName(pipeline.Error()));
            return Result<GraphTexture>::Failure(pipeline.Error());
        }

        EditorPickRecord record;
        record.resourceMap = opened.resources[stepIndex].Get();
        record.parameters = parameters;
        record.pipeline = pipeline.Value();
        record.constants = constants;
        record.step = step;
        GraphPassAccesses accesses(graph);
        switch (step) {
        case EditorPickStep::Point:
            record.groups = EditorPickGroups(pixels);
            accesses.Texture(inputs.hitProxyIds, graphics::ResourceAccess::SrvCompute)
                .Texture(inputs.hitProxySections, graphics::ResourceAccess::SrvCompute)
                .Texture(inputs.hitProxyDepth, graphics::ResourceAccess::SrvCompute)
                .BufferView(inputs.instanceIds, graphics::ResourceAccess::SrvCompute)
                .TextureView(write.Value(), graphics::ResourceAccess::UavCompute);
            break;
        case EditorPickStep::RectClear:
            record.groups = EditorPickGroups(rows);
            accesses.BufferView(seen, graphics::ResourceAccess::UavCompute);
            break;
        case EditorPickStep::RectMark:
            record.groups = EditorPickGroups(pixels);
            accesses.Texture(inputs.hitProxyIds, graphics::ResourceAccess::SrvCompute)
                .BufferView(seen, graphics::ResourceAccess::UavCompute);
            break;
        case EditorPickStep::RectCount:
            record.groups = EditorPickGroups(rows);
            accesses.BufferView(inputs.instanceIds, graphics::ResourceAccess::SrvCompute)
                .BufferView(seen, graphics::ResourceAccess::UavCompute)
                .BufferView(groupCounts, graphics::ResourceAccess::UavCompute);
            break;
        case EditorPickStep::RectScan:
            record.groups = ComputeGroupCount{1u, 1u, 1u};
            accesses.BufferView(groupCounts, graphics::ResourceAccess::UavCompute)
                .TextureView(write.Value(), graphics::ResourceAccess::UavCompute);
            break;
        case EditorPickStep::RectWrite:
            record.groups = EditorPickGroups(rows);
            accesses.BufferView(inputs.instanceIds, graphics::ResourceAccess::SrvCompute)
                .BufferView(seen, graphics::ResourceAccess::UavCompute)
                .BufferView(groupCounts, graphics::ResourceAccess::UavCompute)
                .TextureView(write.Value(), graphics::ResourceAccess::UavCompute);
            break;
        case EditorPickStep::Reject:
            record.groups = ComputeGroupCount{1u, 1u, 1u};
            accesses.TextureView(write.Value(), graphics::ResourceAccess::UavCompute);
            break;
        }

        if (auto added = graph.AddPass(
                EditorPickPassName, GraphPassKind::Compute, GraphPassFlags::None, accesses,
                [record](GraphPassContext& pass) noexcept { ExecuteEditorPick(pass, record); });
            !added) {
            return Result<GraphTexture>::Failure(added.Error());
        }
    }

    return Result<GraphTexture>::Success(result.Value());
}

Result<void> OpenSelectionOutline(Allocator& allocator, ShaderSet& shaders,
                                  const SharedConstantSlotTable& slots,
                                  SelectionOutlineShaders& out) noexcept {
    auto vertex = shaders.FindEntry(FullscreenTriangleVertexType.hash, shader::NoVertexInputType);
    auto pixel = shaders.FindEntry(SelectionOutlinePixelType.hash, shader::NoVertexInputType);
    if (!vertex || !pixel) {
        return Result<void>::Failure(!vertex ? vertex.Error() : pixel.Error());
    }

    SelectionOutlineShaders opened;
    opened.vertexEntry = vertex.Value();
    if (auto made = OpenFullscreenPixelShader(
            allocator, shaders, slots, vertex.Value(), pixel.Value(),
            shader::ShaderParameterLayoutOf<SelectionOutlineParameters>(),
            graphics::PipelineBindingNames{}, "selection outline", opened.pixel);
        !made) {
        return made;
    }

    out = Move(opened);
    return Result<void>::Success();
}

Result<void> AddSelectionOutlinePass(RenderGraph& graph, PipelineCache& cache, ShaderSet& shaders,
                                     const SelectionOutlineShaders& opened,
                                     const SelectionOutlineInputs& inputs) noexcept {
    if (!opened.pixel.IsOpen() || inputs.sceneColor.IsNull() || inputs.sceneDepth.IsNull() ||
        inputs.selectionDepth.IsNull() || inputs.selectionCode.IsNull() ||
        inputs.swapChain.IsNull() == inputs.outputTexture.IsNull() || inputs.outputSize.x <= 0 ||
        inputs.outputSize.y <= 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto request = FullscreenPipelineRequest(shaders, opened.pixel.entry, inputs.outputFormat);
    if (!request) {
        return Result<void>::Failure(request.Error());
    }

    GraphicsPipelineRequest pipelineRequest = request.Value();
    pipelineRequest.vertexEntry = opened.vertexEntry;
    pipelineRequest.state.drawConstantBytes = sizeof(SelectionOutlineConstants);
    auto pipeline = cache.FindOrCreate(pipelineRequest);
    if (!pipeline) {
        Log::Error(LogRenderer,
                   "Renderer selection outline pipeline could not be created: "
                   "{Error}",
                   ErrorCodeName(pipeline.Error()));
        return Result<void>::Failure(pipeline.Error());
    }

    SelectionOutlineParameters* parameters = graph.AllocateParameters<SelectionOutlineParameters>();
    if (parameters == nullptr) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    parameters->selectionSceneColor.texture = inputs.sceneColor;
    parameters->selectionSceneDepth.texture = inputs.sceneDepth;
    parameters->editorSelectionDepth.texture = inputs.selectionDepth;
    parameters->editorSelectionCode.texture = inputs.selectionCode;
    GraphPassAccesses accesses(graph);
    const GraphLoadAction load =
        inputs.clearOutput ? GraphLoadAction::Clear : GraphLoadAction::Load;
    if (!inputs.swapChain.IsNull()) {
        accesses.SwapChainTarget(inputs.swapChain, load, inputs.clear);
    } else {
        GraphColorTarget color;
        color.texture = inputs.outputTexture;
        color.load = load;
        color.clear = inputs.clear;
        accesses.ColorTarget(color);
    }

    accesses.Texture(inputs.sceneColor, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.sceneDepth, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.selectionDepth, graphics::ResourceAccess::SrvGraphics)
        .Texture(inputs.selectionCode, graphics::ResourceAccess::SrvGraphics);

    struct OutlineRecord {
        SharedConstantSlotMap slotMap;
        const ShaderResourceMap* resourceMap = nullptr;
        const SelectionOutlineParameters* parameters = nullptr;
        graphics::PipelineHandle pipeline;
        graphics::Viewport viewport;
        graphics::ScissorRect scissor;
        SelectionOutlineConstants constants{};
    };

    OutlineRecord record;
    record.slotMap = opened.pixel.slotMap;
    record.resourceMap = opened.pixel.resourceMap.Get();
    record.parameters = parameters;
    record.pipeline = pipeline.Value();
    record.viewport = graphics::Viewport{static_cast<float>(inputs.outputRectMin.x),
                                         static_cast<float>(inputs.outputRectMin.y),
                                         static_cast<float>(inputs.outputSize.x),
                                         static_cast<float>(inputs.outputSize.y),
                                         0.0f,
                                         1.0f};
    record.scissor = graphics::ScissorRect{
        static_cast<uint32>(inputs.outputRectMin.x), static_cast<uint32>(inputs.outputRectMin.y),
        static_cast<uint32>(inputs.outputSize.x), static_cast<uint32>(inputs.outputSize.y)};
    record.constants.outputRect = {inputs.outputRectMin.x, inputs.outputRectMin.y,
                                   inputs.outputSize.x, inputs.outputSize.y};
    record.constants.sceneRect = {inputs.viewRectMin.x, inputs.viewRectMin.y, inputs.renderSize.x,
                                  inputs.renderSize.y};
    record.constants.selectionColor = inputs.selectionColor;
    record.constants.subduedColor = inputs.subduedColor;
    auto added = graph.AddPass(
        SelectionOutlinePassName, GraphPassKind::Raster, GraphPassFlags::None, accesses,
        [record](GraphPassContext& pass) noexcept {
            graphics::CommandContext& commands = pass.Commands();
            commands.SetPipeline(record.pipeline);
            commands.SetViewport(record.viewport);
            commands.SetScissor(record.scissor);
            if (!pass.SetParameters(*record.resourceMap, record.parameters) ||
                !commands.SetDrawConstants(graphics::DrawConstantBytes(record.constants))) {
                // 그리지 않으면 표시 대상에 장면이 빠진다 — 원인을 남긴다(그래프마다 한 번).
                Log::Error(LogRenderer, "Renderer selection outline could not bind its "
                                        "resources; the view is not shown this frame");
                return;
            }

            DrawFullscreenTriangle(commands);
        });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

} // namespace rocks::render
