#include <Renderer/LightGridGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Graphics/Device.h>
#include <RenderBase/ComputeDispatch.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/ShaderSet.h>
#include <Renderer/LightGridFeedback.h>
#include <Renderer/RendererLog.h>
#include <RendererShaders/RendererShaderParameters.h>
#include <RendererShaders/RendererShaderParameters.shaderparams.h>
#include <RendererShaders/RendererShaderTypes.h>

namespace rocks::render {

namespace {

TraceScopeName LightGridCountPassName("Renderer.LightGridCount");
TraceScopeName LightGridScanGroupPassName("Renderer.LightGridScanGroup");
TraceScopeName LightGridScanAddPassName("Renderer.LightGridScanAdd");
TraceScopeName LightGridWritePassName("Renderer.LightGridWrite");
TraceScopeName LightGridFeedbackPassName("Renderer.LightGridFeedback");
// scan 단계 수 상한이다(그룹 128이면 128^8 원소 — uint32 셀 수를 넘는다).
constexpr uint32 MaxScanLevels = 8;
// 한 dispatch가 묶는 읽기·쓰기 버퍼 view 수 상한(파이프라인 이름 slot)이다.
constexpr uint32 MaxDispatchReads = 3;
constexpr uint32 MaxDispatchWrites = 2;

// CS 하나의 dispatch다(pass 람다가 값으로 잡는다).
struct LightGridDispatch {
    graphics::PipelineHandle pipeline;
    GraphBufferView reads[MaxDispatchReads];
    uint32 readCount = 0;
    GraphBufferView writes[MaxDispatchWrites];
    uint32 writeCount = 0;
    bool scan = false;
    LightGridConstants grid;
    LightGridScanConstants scanConstants;
    ComputeGroupCount groups;
};

void ExecuteLightGrid(GraphPassContext& pass, const LightGridDispatch& dispatch) noexcept {
    graphics::CommandContext& commands = pass.Commands();
    commands.SetPipeline(dispatch.pipeline);
    for (uint32 index = 0; index < dispatch.readCount; ++index) {
        commands.SetBufferView(index, pass.View(dispatch.reads[index]));
    }

    for (uint32 index = 0; index < dispatch.writeCount; ++index) {
        commands.SetWritableBufferView(index, pass.View(dispatch.writes[index]));
    }

    const Result<void> set =
        dispatch.scan
            ? commands.SetDrawConstants(graphics::DrawConstantBytes(dispatch.scanConstants))
            : commands.SetDrawConstants(graphics::DrawConstantBytes(dispatch.grid));
    if (!set) {
        Log::Error(LogRenderer, "Renderer light grid constants could not be set; the dispatch is "
                                "skipped");
        return;
    }

    commands.Dispatch(dispatch.groups.x, dispatch.groups.y, dispatch.groups.z);
}

Result<void> AddDispatch(RenderGraph& graph, TraceScopeName& name,
                         const LightGridDispatch& dispatch) noexcept {
    GraphPassAccesses accesses(graph);
    for (uint32 index = 0; index < dispatch.readCount; ++index) {
        accesses.BufferView(dispatch.reads[index], graphics::ResourceAccess::SrvCompute);
    }

    for (uint32 index = 0; index < dispatch.writeCount; ++index) {
        accesses.BufferView(dispatch.writes[index], graphics::ResourceAccess::UavCompute);
    }

    auto added = graph.AddPass(
        name, GraphPassKind::Compute, GraphPassFlags::None, accesses,
        [dispatch](GraphPassContext& pass) noexcept { ExecuteLightGrid(pass, dispatch); });
    return added ? Result<void>::Success() : Result<void>::Failure(added.Error());
}

} // namespace

Result<UintBuffer> CreateUintBuffer(RenderGraph& graph, uint32 elements,
                                    const char* name) noexcept {
    graphics::BufferDesc desc;
    desc.size = static_cast<uint64>(elements > 0 ? elements : 1) * sizeof(uint32);
    desc.usage = graphics::BufferUsage::ShaderRead | graphics::BufferUsage::ShaderWrite;
    auto buffer = graph.CreateBuffer(desc, name);
    if (!buffer) {
        return Result<UintBuffer>::Failure(buffer.Error());
    }

    graphics::BufferViewDesc readDesc;
    readDesc.format = graphics::PixelFormat::R32Uint;
    graphics::BufferViewDesc writeDesc = readDesc;
    writeDesc.access = graphics::ViewAccess::ReadWrite;
    auto read = graph.CreateBufferView(buffer.Value(), readDesc);
    auto write = graph.CreateBufferView(buffer.Value(), writeDesc);
    if (!read || !write) {
        return Result<UintBuffer>::Failure(!read ? read.Error() : write.Error());
    }

    return Result<UintBuffer>::Success(UintBuffer{buffer.Value(), read.Value(), write.Value()});
}

namespace {

// float4 원소를 올린 읽기 전용 typed 버퍼다(비어 있으면 0 하나 — view는 0원소일 수 없다).
Result<GraphBuffer> UploadFloat4Buffer(RenderGraph& graph, Span<const shader::ShaderFloat4> values,
                                       const char* name, GraphBufferView& view) noexcept {
    const shader::ShaderFloat4 zero{};
    const Span<const shader::ShaderFloat4> upload =
        values.IsEmpty() ? Span<const shader::ShaderFloat4>(&zero, 1) : values;
    graphics::BufferDesc desc;
    desc.size = upload.Size() * sizeof(shader::ShaderFloat4);
    desc.usage = graphics::BufferUsage::ShaderRead;
    auto buffer = graph.CreateBuffer(desc, name);
    if (!buffer) {
        return buffer;
    }

    if (auto uploaded = graph.UploadBuffer(
            buffer.Value(),
            Span<const uint8>(reinterpret_cast<const uint8*>(upload.Data()), desc.size));
        !uploaded) {
        return Result<GraphBuffer>::Failure(uploaded.Error());
    }

    graphics::BufferViewDesc viewDesc;
    viewDesc.format = graphics::PixelFormat::RGBA32Float;
    auto created = graph.CreateBufferView(buffer.Value(), viewDesc);
    if (!created) {
        return Result<GraphBuffer>::Failure(created.Error());
    }

    view = created.Value();
    return buffer;
}

Result<graphics::PipelineHandle> CreatePipeline(ShaderSet& shaders, PipelineCache& cache,
                                                const shader::ShaderTypeName& type,
                                                uint32 constantBytes, Span<const char* const> reads,
                                                Span<const char* const> writes,
                                                const char* writeTexture = nullptr) noexcept {
    auto entry = shaders.FindEntry(type.hash, shader::NoVertexInputType, 0);
    if (!entry) {
        Log::Error(LogRenderer,
                   "Renderer light grid shader {Type} is missing from the engine "
                   "shader set: {Error}",
                   type.name, ErrorCodeName(entry.Error()));
        return Result<graphics::PipelineHandle>::Failure(entry.Error());
    }

    ComputePipelineRequest request;
    request.set = &shaders;
    request.computeEntry = entry.Value();
    request.state.drawConstantBytes = constantBytes;
    for (usize index = 0; index < reads.Size(); ++index) {
        request.state.bindings.bufferViews[index] = reads[index];
    }

    for (usize index = 0; index < writes.Size(); ++index) {
        request.state.bindings.writableBuffers[index] = writes[index];
    }

    if (writeTexture != nullptr) {
        request.state.bindings.writableTextures[0] = writeTexture;
    }

    auto pipeline = cache.FindOrCreate(request);
    if (!pipeline) {
        Log::Error(LogRenderer, "Renderer light grid pipeline {Type} could not be created: {Error}",
                   type.name, ErrorCodeName(pipeline.Error()));
    }

    return pipeline;
}

} // namespace

Result<void> PrepareLightGridPipelines(ShaderSet& shaders, PipelineCache& cache,
                                       LightGridPipelines& out) noexcept {
    if (out.ready) {
        return Result<void>::Success();
    }

    const char* const countReads[] = {LightGridCullingName};
    const char* const countWrites[] = {LightGridCountsOutName};
    const char* const scanGroupReads[] = {LightGridScanInputName};
    const char* const scanGroupWrites[] = {LightGridScanOutputName, LightGridScanGroupSumsName};
    const char* const scanAddReads[] = {LightGridScanGroupOffsetsName};
    const char* const scanAddWrites[] = {LightGridScanOutputName};
    const char* const writeReads[] = {LightGridCullingName, LightGridCountsName,
                                      LightGridOffsetsName};
    const char* const writeWrites[] = {LightGridOutName};
    auto count = CreatePipeline(shaders, cache, LightGridCountComputeType,
                                sizeof(LightGridConstants), countReads, countWrites);
    auto scanGroup =
        CreatePipeline(shaders, cache, LightGridScanGroupComputeType,
                       sizeof(LightGridScanConstants), scanGroupReads, scanGroupWrites);
    auto scanAdd = CreatePipeline(shaders, cache, LightGridScanAddComputeType,
                                  sizeof(LightGridScanConstants), scanAddReads, scanAddWrites);
    auto write = CreatePipeline(shaders, cache, LightGridWriteComputeType,
                                sizeof(LightGridConstants), writeReads, writeWrites);
    const char* const feedbackReads[] = {LightGridFeedbackSourceName};
    auto feedback =
        CreatePipeline(shaders, cache, LightGridFeedbackComputeType, sizeof(LightGridConstants),
                       feedbackReads, {}, LightGridFeedbackTargetName);
    if (!count || !scanGroup || !scanAdd || !write || !feedback) {
        return Result<void>::Failure(!count       ? count.Error()
                                     : !scanGroup ? scanGroup.Error()
                                     : !scanAdd   ? scanAdd.Error()
                                     : !write     ? write.Error()
                                                  : feedback.Error());
    }

    out.count = count.Value();
    out.scanGroup = scanGroup.Value();
    out.scanAdd = scanAdd.Value();
    out.write = write.Value();
    out.feedback = feedback.Value();
    out.ready = true;
    return Result<void>::Success();
}

Result<UintBuffer> AddExclusiveScanPasses(RenderGraph& graph, const LightGridPipelines& pipelines,
                                          GraphBufferView input, uint32 count,
                                          const char* name) noexcept {
    // 다단계 배타 scan: values[0] = 결과, values[k] = 단계 k − 1 그룹 합의 scan.
    UintBuffer values[MaxScanLevels];
    uint32 sizes[MaxScanLevels] = {};
    uint32 levels = 0;
    uint32 size = count;
    for (;;) {
        if (levels == MaxScanLevels) {
            Log::Error(LogRenderer, "Renderer prefix scan needs more than {Levels} levels",
                       MaxScanLevels);
            return Result<UintBuffer>::Failure(ErrorCode::CapacityExceeded);
        }

        const uint32 groups = GroupsFor(size, LightGridScanGroupSize);
        auto output = CreateUintBuffer(graph, size, name);
        auto sums = CreateUintBuffer(graph, groups, "LightGridScanSums");
        if (!output || !sums) {
            return Result<UintBuffer>::Failure(!output ? output.Error() : sums.Error());
        }

        LightGridDispatch scan;
        scan.pipeline = pipelines.scanGroup;
        scan.reads[0] = input;
        scan.readCount = 1;
        scan.writes[0] = output.Value().write;
        scan.writes[1] = sums.Value().write;
        scan.writeCount = 2;
        scan.scan = true;
        scan.scanConstants.counts = {size, 0u, 0u, 0u};
        scan.groups = WrapGroupCount(groups);
        if (auto added = AddDispatch(graph, LightGridScanGroupPassName, scan); !added) {
            return Result<UintBuffer>::Failure(added.Error());
        }

        values[levels] = output.Value();
        sizes[levels] = size;
        ++levels;
        if (groups == 1) {
            break;
        }

        input = sums.Value().read;
        size = groups;
    }

    // 위 단계부터 그룹 합의 scan을 아래 단계에 더한다.
    for (uint32 level = levels - 1; level > 0; --level) {
        LightGridDispatch add;
        add.pipeline = pipelines.scanAdd;
        add.reads[0] = values[level].read;
        add.readCount = 1;
        add.writes[0] = values[level - 1].write;
        add.writeCount = 1;
        add.scan = true;
        add.scanConstants.counts = {sizes[level - 1], 0u, 0u, 0u};
        add.groups = WrapGroupCount(GroupsFor(sizes[level - 1], LightGridScanGroupSize));
        if (auto added = AddDispatch(graph, LightGridScanAddPassName, add); !added) {
            return Result<UintBuffer>::Failure(added.Error());
        }
    }

    return Result<UintBuffer>::Success(values[0]);
}

Result<void> AddLightGridPasses(RenderGraph& graph, const LightGridPipelines& pipelines,
                                const RenderView& view, const ViewLightGrid& grid,
                                LightGridGraphOutput& out) noexcept {
    GraphBufferView lightDataView;
    auto lightData =
        UploadFloat4Buffer(graph, grid.forwardLightData.View(), "LightData", lightDataView);
    if (!lightData) {
        return Result<void>::Failure(lightData.Error());
    }

    out.lightData = lightData.Value();
    out.lightDataView = lightDataView;
    // local 광원도 반사 capture도 없으면 CS 없이 (0, 0) 머리만 올린다(셰이딩은 둘 다 0이면 grid를
    // 읽지 않는다).
    if (grid.localCount == 0 && grid.captureCount == 0) {
        const uint32 empty[LightGridHeaderUints] = {};
        graphics::BufferDesc desc;
        desc.size = sizeof(empty);
        desc.usage = graphics::BufferUsage::ShaderRead;
        auto buffer = graph.CreateBuffer(desc, "LightGrid");
        if (!buffer) {
            return Result<void>::Failure(buffer.Error());
        }

        if (auto uploaded = graph.UploadBuffer(
                buffer.Value(),
                Span<const uint8>(reinterpret_cast<const uint8*>(empty), desc.size));
            !uploaded) {
            return uploaded;
        }

        graphics::BufferViewDesc viewDesc;
        viewDesc.format = graphics::PixelFormat::R32Uint;
        auto view = graph.CreateBufferView(buffer.Value(), viewDesc);
        if (!view) {
            return Result<void>::Failure(view.Error());
        }

        out.grid = buffer.Value();
        out.gridView = view.Value();
        return Result<void>::Success();
    }

    const LightGridLayout& layout = grid.layout;
    const uint32 cells = layout.CellCount();
    // 머리 수(capture가 있으면 셀 × 2 — 30.3절 RS7b3)다. 개수·scan·쓰기 CS가 이 수만큼 돈다.
    const uint32 virtualCells = layout.VirtualCellCount();
    GraphBufferView cullingView;
    auto culling =
        UploadFloat4Buffer(graph, grid.localCulling.View(), "LightGridCulling", cullingView);
    auto counts = CreateUintBuffer(graph, virtualCells, "LightGridCounts");
    auto gridBuffer = CreateUintBuffer(graph, layout.GridElements(), "LightGrid");
    if (!culling || !counts || !gridBuffer) {
        return Result<void>::Failure(!culling  ? culling.Error()
                                     : !counts ? counts.Error()
                                               : gridBuffer.Error());
    }

    LightGridConstants constants;
    const LightGridProjection projection = LightGridProjectionOf(view);
    constants.gridSize = {layout.sizeX, layout.sizeY, layout.sizeZ, layout.pixelSize};
    constants.zParams = {static_cast<float>(layout.zParams.b), static_cast<float>(layout.zParams.o),
                         static_cast<float>(layout.zParams.s),
                         static_cast<float>(layout.nearPlane)};
    constants.projectionX = {static_cast<float>(projection.x.a), static_cast<float>(projection.x.b),
                             static_cast<float>(projection.x.c),
                             static_cast<float>(projection.x.d)};
    constants.projectionY = {static_cast<float>(projection.y.a), static_cast<float>(projection.y.b),
                             static_cast<float>(projection.y.c),
                             static_cast<float>(projection.y.d)};
    constants.tile = {static_cast<float>(2.0 * layout.pixelSize / view.renderSize.x),
                      static_cast<float>(-2.0 * layout.pixelSize / view.renderSize.y),
                      static_cast<float>(LightGridLastSliceDepth), 0.0f};
    constants.counts = {grid.localCount, layout.listCapacity, cells, grid.captureCount};
    const ComputeGroupCount cellGroups =
        WrapGroupCount(GroupsFor(virtualCells, LightGridCellGroupSize));

    // 1. 셀마다 개수.
    LightGridDispatch countDispatch;
    countDispatch.pipeline = pipelines.count;
    countDispatch.reads[0] = cullingView;
    countDispatch.readCount = 1;
    countDispatch.writes[0] = counts.Value().write;
    countDispatch.writeCount = 1;
    countDispatch.grid = constants;
    countDispatch.groups = cellGroups;
    if (auto added = AddDispatch(graph, LightGridCountPassName, countDispatch); !added) {
        return added;
    }

    // 2. 다단계 배타 scan(셀 시작).
    auto offsets = AddExclusiveScanPasses(graph, pipelines, counts.Value().read, virtualCells,
                                          "LightGridScan");
    if (!offsets) {
        return Result<void>::Failure(offsets.Error());
    }

    // 3. 셀 머리와 목록.
    LightGridDispatch writeDispatch;
    writeDispatch.pipeline = pipelines.write;
    writeDispatch.reads[0] = cullingView;
    writeDispatch.reads[1] = counts.Value().read;
    writeDispatch.reads[2] = offsets.Value().read;
    writeDispatch.readCount = 3;
    writeDispatch.writes[0] = gridBuffer.Value().write;
    writeDispatch.writeCount = 1;
    writeDispatch.grid = constants;
    writeDispatch.groups = cellGroups;
    if (auto added = AddDispatch(graph, LightGridWritePassName, writeDispatch); !added) {
        return added;
    }

    out.grid = gridBuffer.Value().buffer;
    out.gridView = gridBuffer.Value().read;
    return Result<void>::Success();
}

Result<GraphTexture> AddLightGridFeedbackPass(RenderGraph& graph,
                                              const LightGridPipelines& pipelines,
                                              const ViewLightGrid& grid,
                                              GraphBufferView gridView) noexcept {
    graphics::TextureDesc desc;
    desc.width = LightGridFeedbackWidth;
    desc.height = 1;
    desc.format = LightGridFeedbackFormat;
    desc.usage = graphics::TextureUsage::RenderTarget | graphics::TextureUsage::Storage;
    auto board = graph.CreateTexture(desc, "LightGridFeedback");
    if (!board) {
        return board;
    }

    graphics::TextureViewDesc viewDesc;
    viewDesc.access = graphics::ViewAccess::ReadWrite;
    auto target = graph.CreateTextureView(board.Value(), viewDesc);
    if (!target) {
        return Result<GraphTexture>::Failure(target.Error());
    }

    // 셰이더는 counts만 읽는다.
    LightGridConstants constants;
    constants.counts = {grid.localCount, grid.layout.listCapacity, grid.layout.CellCount(),
                        grid.captureCount};
    const graphics::PipelineHandle pipeline = pipelines.feedback;
    const GraphTextureView write = target.Value();
    GraphPassAccesses accesses(graph);
    accesses.BufferView(gridView, graphics::ResourceAccess::SrvCompute)
        .TextureView(write, graphics::ResourceAccess::UavCompute);
    auto added = graph.AddPass(
        LightGridFeedbackPassName, GraphPassKind::Compute, GraphPassFlags::None, accesses,
        [pipeline, gridView, write, constants](GraphPassContext& pass) noexcept {
            graphics::CommandContext& commands = pass.Commands();
            commands.SetPipeline(pipeline);
            commands.SetBufferView(0, pass.View(gridView));
            commands.SetWritableTexture(0, pass.View(write));
            if (!commands.SetDrawConstants(graphics::DrawConstantBytes(constants))) {
                Log::Error(LogRenderer, "Renderer light grid feedback constants could not be set; "
                                        "the dispatch is skipped");
                return;
            }

            commands.Dispatch(1, 1, 1);
        });
    return added ? Result<GraphTexture>::Success(board.Value())
                 : Result<GraphTexture>::Failure(added.Error());
}

} // namespace rocks::render
