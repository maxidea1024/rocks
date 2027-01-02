#include <Renderer/VirtualShadowPagesGpu.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Graphics/Device.h>
#include <Platform/Memory.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/LightGridGpu.h>
#include <Renderer/RendererLog.h>
#include <Renderer/VirtualShadowMapData.h>
#include <Renderer/VirtualShadowMapList.h>
#include <Renderer/VirtualShadowPoolPressure.h>
#include <Renderer/VirtualShadowScreen.h>
#include <Renderer/VirtualShadowSettings.h>
#include <RendererShaders/VirtualShadowShaderParameters.h>
#include <RendererShaders/VirtualShadowShaderParameters.shaderparams.h>
#include <RendererShaders/VirtualShadowShaderTypes.h>
#include <Shared/VirtualShadowPageLayout.h>
#include <TraceCapture/TraceCounter.h>

#include "EngineComputeDispatch.h"
#include "OwnedBuffer.h"
#include "PostPassHelpers.h"
#include "RadiaLightingPasses.h"
#include "ViewHistory.h"

namespace rocks::render {

namespace virtual_shadow_pages_gpu {

namespace layout = virtual_shadow_layout;

TraceScopeName ClearTablePassName("Renderer.VirtualShadowClearTable");
TraceScopeName ClearRunPassName("Renderer.VirtualShadowClearRun");
TraceScopeName CopyMapsPassName("Renderer.VirtualShadowCopyMaps");
TraceScopeName ClearBoardPassName("Renderer.VirtualShadowClearStats");
TraceScopeName MarkPassName("Renderer.VirtualShadowMarkPages");
TraceScopeName InvalidatePassName("Renderer.VirtualShadowInvalidate");
TraceScopeName UpdatePassName("Renderer.VirtualShadowUpdatePages");
TraceScopeName SortPassName("Renderer.VirtualShadowSortPages");
TraceScopeName CountPassName("Renderer.VirtualShadowCountRequests");
TraceScopeName AllocatePassName("Renderer.VirtualShadowAllocatePages");
TraceScopeName LinkPassName("Renderer.VirtualShadowLinkPages");
TraceScopeName PreparePassName("Renderer.VirtualShadowPreparePages");
TraceScopeName InitPassName("Renderer.VirtualShadowInitPages");
TraceScopeName MergePassName("Renderer.VirtualShadowMergePages");
TraceScopeName StatsPassName("Renderer.VirtualShadowStats");

// Trace의 수다(Docs/Design/VirtualShadows 13.6절). GPU가 센 것은 몇 프레임 뒤에 오므로 센 프레임의
// 번호를 함께 낸다. 그 번호를 프레임의 번호와 견주어 느린 프레임의 수를 찾는다.
TraceCounter FrameCounter{"virtual_shadow.frame", TraceCounterKind::Integer,
                          TraceCounterUnit::Count, TraceCounterMode::Always};
TraceCounter InvalidationCounter{"virtual_shadow.invalidations", TraceCounterKind::Integer,
                                 TraceCounterUnit::Count, TraceCounterMode::Always};
TraceCounter StatsFrameCounter{"virtual_shadow.stats.frame", TraceCounterKind::Integer,
                               TraceCounterUnit::Count, TraceCounterMode::Always};
TraceCounter UsedPagesCounter{"virtual_shadow.stats.used_pages", TraceCounterKind::Integer,
                              TraceCounterUnit::Count, TraceCounterMode::Always};
TraceCounter NewPagesCounter{"virtual_shadow.stats.new_pages", TraceCounterKind::Integer,
                             TraceCounterUnit::Count, TraceCounterMode::Always};
TraceCounter InitializedPagesCounter{"virtual_shadow.stats.initialized_pages",
                                     TraceCounterKind::Integer, TraceCounterUnit::Count,
                                     TraceCounterMode::Always};
TraceCounter FailedRequestsCounter{"virtual_shadow.stats.failed_requests",
                                   TraceCounterKind::Integer, TraceCounterUnit::Count,
                                   TraceCounterMode::Always};

constexpr char RecordsLabel[] = "VirtualShadowRecords";
constexpr char OrderLabel[] = "VirtualShadowOrder";
constexpr char DepthsLabel[] = "VirtualShadowDepths";
constexpr char TableLabel[] = "VirtualShadowTable";
constexpr char PreviousTableLabel[] = "VirtualShadowPreviousTable";
constexpr char BoardLabel[] = "VirtualShadowStats";

// 셰이더의 thread group 크기다(VirtualShadow*.rsf).
constexpr uint32 PageGroupThreads = 128;
constexpr uint32 SmallGroupThreads = 64;
// 셰이더의 VirtualShadowRunFirst, VirtualShadowRunReset, VirtualShadowRunRedraw,
// VirtualShadowRunResetHzb다.
constexpr uint32 RunFirst = 1;
constexpr uint32 RunReset = 2;
constexpr uint32 RunRedraw = 4;
constexpr uint32 RunResetHzb = 8;
// 통계 판의 가로 칸이다: 줄 수 있던 페이지, 표에 없던 요청, 받지 못한 요청, 초기화한 페이지.
constexpr uint32 BoardWidth = 4;

graphics::PipelineBindingNames BindingNames() noexcept {
    graphics::PipelineBindingNames names;
    names.bufferViews[0] = VirtualShadowMapsName;
    names.bufferViews[1] = VirtualShadowBlocksName;
    names.bufferViews[2] = VirtualShadowRemapsName;
    names.bufferViews[3] = VirtualShadowMarksName;
    names.bufferViews[4] = VirtualShadowPreviousOrderName;
    names.bufferViews[5] = VirtualShadowOffsetsName;
    names.bufferViews[6] = VirtualShadowInvalidationsName;
    names.bufferViews[7] = VirtualShadowRedrawName;
    names.writableBuffers[0] = VirtualShadowRecordsName;
    names.writableBuffers[1] = VirtualShadowOrderName;
    names.writableBuffers[2] = VirtualShadowTableName;
    names.writableBuffers[3] = VirtualShadowRequestsName;
    names.writableBuffers[4] = VirtualShadowFlagsName;
    names.writableBuffers[5] = VirtualShadowStateName;
    names.writableBuffers[6] = VirtualShadowInitPagesName;
    names.writableBuffers[7] = VirtualShadowCountsName;
    names.writableTextures[8] = VirtualShadowDepthsName;
    names.writableTextures[9] = VirtualShadowStatsName;
    return names;
}

// 한 실행의 pass들을 차례로 넣는다. 처음 난 오류 뒤로는 넣지 않는다.
class Recorder {
public:
    Recorder(const SceneGpuFrame& frame, const VirtualShadowPageConstants& constants) noexcept
        : frame_(frame), constants_(constants) {
    }

    void Dispatch(const PostShaderPass& pass, const VirtualShadowPageParameters* parameters,
                  TraceScopeName& name, ComputeGroupCount groups,
                  const engine_compute::IndirectGroups& indirect = {}) noexcept {
        if (status_) {
            status_ = engine_compute::AddDispatch(
                frame_.graph, frame_.cache, frame_.shaders, pass.entry, *pass.map, BindingNames(),
                parameters, constants_, GraphTextureView{}, groups, name, indirect);
        }
    }

    // counts의 앞쪽 합이다. 실패하면 null view를 준다.
    GraphBufferView Scan(const LightGridPipelines& pipelines, const UintBuffer& counts,
                         uint32 count, const char* name) noexcept {
        if (!status_) {
            return GraphBufferView{};
        }

        auto sums = AddExclusiveScanPasses(frame_.graph, pipelines, counts.read, count, name);
        if (!sums) {
            status_ = Result<void>::Failure(sums.Error());
            return GraphBufferView{};
        }

        return sums.Value().read;
    }

    Result<void> Status() const noexcept {
        return status_ ? Result<void>::Success() : Result<void>::Failure(status_.Error());
    }

private:
    const SceneGpuFrame& frame_;
    VirtualShadowPageConstants constants_;
    Result<void> status_ = Result<void>::Success();
};

Result<GraphBuffer> UploadMaps(RenderGraph& graph, const VirtualShadowMapList& maps,
                               const VirtualShadowScreen& screen) noexcept {
    const Span<const VirtualShadowMap> list = maps.Maps();
    auto words = graph.Arena().TryNewArray<uint32>(list.Size() * layout::VirtualShadowMapWords);
    if (!words) {
        return Result<GraphBuffer>::Failure(words.Error());
    }

    for (usize number = 0; number < list.Size(); ++number) {
        EncodeVirtualShadowMap(list[number], screen,
                               words.Value().Slice(number * layout::VirtualShadowMapWords,
                                                   layout::VirtualShadowMapWords));
    }

    const Span<const uint8> bytes =
        engine_compute::BytesOf(Span<const uint32>(words.Value().Data(), words.Value().Size()));
    graphics::BufferDesc desc;
    desc.size = bytes.Size();
    desc.usage = graphics::BufferUsage::ShaderRead | graphics::BufferUsage::Raw;
    auto buffer = graph.CreateBuffer(desc, "VirtualShadowMaps");
    if (!buffer) {
        return buffer;
    }

    if (auto uploaded = graph.UploadBuffer(buffer.Value(), bytes); !uploaded) {
        return Result<GraphBuffer>::Failure(uploaded.Error());
    }

    return buffer;
}

// 이 화면의 맵 자료를 표의 끝에 놓는다(8.3절).
Result<void> CopyMaps(RenderGraph& graph, GraphBuffer maps, GraphBuffer table, uint64 tableBytes,
                      uint64 mapBytes) noexcept {
    GraphPassAccesses accesses(graph);
    accesses.Buffer(maps, graphics::ResourceAccess::CopySource)
        .Buffer(table, graphics::ResourceAccess::CopyDestination);
    auto copied =
        graph.AddPass(CopyMapsPassName, GraphPassKind::Copy, GraphPassFlags::None, accesses,
                      [maps, table, tableBytes, mapBytes](GraphPassContext& pass) noexcept {
                          auto result = pass.Commands().CopyBuffer(pass.Buffer(table), tableBytes,
                                                                   pass.Buffer(maps), 0, mapBytes);
                          if (!result) {
                              Log::Error(LogRenderer,
                                         "The virtual shadow map data could not be copied "
                                         "({Error}); virtual shadows are wrong in this view",
                                         ErrorCodeName(result.Error()));
                          }
                      });
    return copied ? Result<void>::Success() : Result<void>::Failure(copied.Error());
}

Result<GraphBufferView> UploadRemaps(RenderGraph& graph,
                                     Span<const VirtualShadowMapRemap> remaps) noexcept {
    auto words = graph.Arena().TryNewArray<uint32>(remaps.Size() * layout::VirtualShadowRemapWords);
    if (!words) {
        return Result<GraphBufferView>::Failure(words.Error());
    }

    for (usize number = 0; number < remaps.Size(); ++number) {
        uint32* const row = words.Value().Data() + number * layout::VirtualShadowRemapWords;
        row[0] = remaps[number].map;
        row[1] = static_cast<uint32>(remaps[number].shift.x);
        row[2] = static_cast<uint32>(remaps[number].shift.y);
        row[3] = 0;
    }

    return engine_compute::UploadRawBuffer(
        graph,
        engine_compute::BytesOf(Span<const uint32>(words.Value().Data(), words.Value().Size())),
        "VirtualShadowRemaps");
}

// 페이지의 표시 뒤에 칸의 표시를 잇는다. GPU는 둘 다 칸으로 센다.
Result<GraphBufferView> UploadMarks(RenderGraph& graph, Span<const VirtualShadowPageMark> marks,
                                    Span<const VirtualShadowCellMark> cells) noexcept {
    constexpr uint32 Cells = layout::VirtualShadowMaskCells;
    auto words = graph.Arena().TryNewArray<uint32>((marks.Size() + cells.Size()) *
                                                   layout::VirtualShadowMarkWords);
    if (!words) {
        return Result<GraphBufferView>::Failure(words.Error());
    }

    for (usize number = 0; number < marks.Size(); ++number) {
        const VirtualShadowPageMark& mark = marks[number];
        const uint32 flags = layout::VirtualShadowRequested |
                             (mark.detail ? layout::VirtualShadowRequestDetail : 0u);
        uint32* const row = words.Value().Data() + number * layout::VirtualShadowMarkWords;
        row[0] = mark.map;
        row[1] = mark.mip | flags << 8;
        row[2] = mark.firstX * Cells | mark.firstY * Cells << 16;
        row[3] = (mark.lastX * Cells + Cells - 1) | (mark.lastY * Cells + Cells - 1) << 16;
    }

    for (usize number = 0; number < cells.Size(); ++number) {
        const VirtualShadowCellMark& mark = cells[number];
        uint32* const row =
            words.Value().Data() + (marks.Size() + number) * layout::VirtualShadowMarkWords;
        row[0] = mark.map;
        row[1] = 0;
        row[2] = mark.firstX | mark.firstY << 16;
        row[3] = mark.lastX | mark.lastY << 16;
    }

    return engine_compute::UploadRawBuffer(
        graph,
        engine_compute::BytesOf(Span<const uint32>(words.Value().Data(), words.Value().Size())),
        "VirtualShadowMarks");
}

// 상자의 중심은 카메라에서 double로 뺀 뒤 줄인다. 그 오차는 셰이더가 상자를 늘려 덮는다.
Result<GraphBufferView> UploadInvalidations(RenderGraph& graph,
                                            Span<const VirtualShadowInvalidation> invalidations,
                                            const Vec3d& camera) noexcept {
    auto words = graph.Arena().TryNewArray<uint32>(invalidations.Size() *
                                                   layout::VirtualShadowInvalidationWords);
    if (!words) {
        return Result<GraphBufferView>::Failure(words.Error());
    }

    for (usize number = 0; number < invalidations.Size(); ++number) {
        const VirtualShadowInvalidation& entry = invalidations[number];
        const Vec3d center = entry.center - camera;
        const float box[] = {static_cast<float>(center.x),
                             static_cast<float>(center.y),
                             static_cast<float>(center.z),
                             entry.extent.x,
                             entry.extent.y,
                             entry.extent.z};
        static_assert(layout::VirtualShadowInvalidationExtent ==
                          layout::VirtualShadowInvalidationCenter + 3 &&
                      layout::VirtualShadowInvalidationWords ==
                          layout::VirtualShadowInvalidationExtent + 3);
        uint32* const row = words.Value().Data() + number * layout::VirtualShadowInvalidationWords;
        row[layout::VirtualShadowInvalidationFirstMap] = entry.firstMap;
        row[layout::VirtualShadowInvalidationFirstMap + 1] = entry.maps;
        row[layout::VirtualShadowInvalidationFirstMap + 2] =
            (entry.touchesStatic ? layout::VirtualShadowInvalidationStatic : 0u) |
            (entry.wholeMaps ? layout::VirtualShadowInvalidationWholeMap : 0u);
        platform::MemoryCopy(row + layout::VirtualShadowInvalidationCenter, box, sizeof(box));
    }

    return engine_compute::UploadRawBuffer(
        graph,
        engine_compute::BytesOf(Span<const uint32>(words.Value().Data(), words.Value().Size())),
        "VirtualShadowInvalidations");
}

} // namespace virtual_shadow_pages_gpu

VirtualShadowPagesGpu::VirtualShadowPagesGpu(Allocator& allocator) noexcept
    : allocator_(&allocator), redraw_(allocator), hzb_(allocator),
      board_(allocator, virtual_shadow_pages_gpu::BoardLabel) {
}

Result<void> VirtualShadowPagesGpu::Open(ShaderSet& shaders) noexcept {
    Shaders opened;
    struct Request {
        const shader::ShaderTypeName* type;
        PostShaderPass* pass;
    };

    const Request requests[] = {{&VirtualShadowMarkPagesComputeType, &opened.mark},
                                {&VirtualShadowInvalidateComputeType, &opened.invalidate},
                                {&VirtualShadowUpdatePagesComputeType, &opened.update},
                                {&VirtualShadowSortPagesComputeType, &opened.sort},
                                {&VirtualShadowCountRequestsComputeType, &opened.count},
                                {&VirtualShadowAllocatePagesComputeType, &opened.allocate},
                                {&VirtualShadowLinkPagesComputeType, &opened.link},
                                {&VirtualShadowPreparePagesComputeType, &opened.prepare},
                                {&VirtualShadowInitPagesComputeType, &opened.init},
                                {&VirtualShadowMergePagesComputeType, &opened.merge},
                                {&VirtualShadowStatsComputeType, &opened.stats}};
    for (const Request& request : requests) {
        auto pass =
            post_pass::OpenPass(*allocator_, shaders, *request.type, 0,
                                shader::ShaderParameterLayoutOf<VirtualShadowPageParameters>(),
                                virtual_shadow_pages_gpu::BindingNames());
        if (!pass) {
            return Result<void>::Failure(pass.Error());
        }

        *request.pass = Move(pass.Value());
    }

    if (auto redraw = redraw_.Open(shaders); !redraw) {
        return redraw;
    }

    if (auto hzb = hzb_.Open(shaders); !hzb) {
        return hzb;
    }

    shaders_ = Move(opened);
    return Result<void>::Success();
}

void VirtualShadowPagesGpu::Collect(graphics::Device& device) noexcept {
    StatsBoardInfo info;
    while (board_.TryRead(device, info)) {
        ReadStats(info, board_.Words());
    }
}

void VirtualShadowPagesGpu::ReadStats(const StatsBoardInfo& info,
                                      Span<const uint32> words) noexcept {
    constexpr usize Width = virtual_shadow_pages_gpu::BoardWidth;
    VirtualShadowPageStats stats;
    stats.frame = info.frame;
    stats.poolPages = info.capacity;
    stats.poolBias = info.bias;
    for (usize start = 0; start < words.Size(); start += Width) {
        const Span<const uint32> row = words.Slice(start, Width);
        const uint32 given = row[1] - row[2];
        stats.newPages += given;
        stats.failedRequests += row[2];
        stats.initializedPages += row[3];
        // 마지막 실행이 끝났을 때 줄 수 없는 페이지가 이 프레임에 쓴 것이다.
        stats.usedPages = info.capacity - row[0] + given;
    }

    stats_ = stats;
    virtual_shadow_pages_gpu::StatsFrameCounter.Set(stats.frame);
    virtual_shadow_pages_gpu::UsedPagesCounter.Set(stats.usedPages);
    virtual_shadow_pages_gpu::NewPagesCounter.Set(stats.newPages);
    virtual_shadow_pages_gpu::InitializedPagesCounter.Set(stats.initializedPages);
    virtual_shadow_pages_gpu::FailedRequestsCounter.Set(stats.failedRequests);
    // 해상도를 낮출 수 있는 동안은 몇 프레임 안에 스스로 풀린다.
    const bool full = stats.failedRequests != 0;
    if (full && !overflowReported_ && stats.poolBias >= VirtualShadowMaxPoolBias) {
        overflowReported_ = true;
        Log::Warning(
            LogRenderer,
            "The virtual shadow pool of {Pool} pages is full even with every shadow {Bias} "
            "levels coarser: {Failed} pages were not drawn, so their shadows are coarser "
            "still or missing. Raise render.virtual_shadows.max_pages or lower the shadow "
            "resolution",
            stats.poolPages, stats.poolBias, stats.failedRequests);
    }

    overflowReported_ = overflowReported_ && full;
}

void VirtualShadowPagesGpu::RequestReadback(const SceneGpuFrame& frame) noexcept {
    board_.RequestReadback(frame);
}

void VirtualShadowPagesGpu::ReleasePool(Array<RenderHandle>& retired) noexcept {
    using namespace virtual_shadow_pages_gpu;
    HandBackResource(recordsHandle_, retired, RecordsLabel);
    HandBackResource(orderHandle_, retired, OrderLabel);
    HandBackResource(depthsHandle_, retired, DepthsLabel);
    HandBackResource(tableHandle_, retired, TableLabel);
    redraw_.Release(retired);
    poolPages_ = 0;
    complete_ = false;
}

void VirtualShadowPagesGpu::Release(graphics::Device& device,
                                    Array<RenderHandle>& retired) noexcept {
    board_.Release(device, retired);
    ReleasePool(retired);
    hzb_.Release(retired);
    step_ = Step::Idle;
    stats_ = VirtualShadowPageStats{};
}

Result<void> VirtualShadowPagesGpu::PreparePool(const SceneGpuFrame& frame) noexcept {
    using namespace virtual_shadow_pages_gpu;
    RenderGraph& graph = frame.graph;
    const uint32 row = VirtualShadowPoolRowPages(inputs_.poolPages);
    if (!reset_) {
        GraphImportOptions options;
        options.slices = layout::VirtualShadowPoolLayers;
        auto records = graph.ImportBuffer(recordsHandle_, RecordsLabel);
        auto order = graph.ImportBuffer(orderHandle_, OrderLabel);
        auto depths = graph.ImportTexture(depthsHandle_, DepthsLabel, options);
        if (!records || !order || !depths) {
            return Result<void>::Failure(!records ? records.Error()
                                         : !order ? order.Error()
                                                  : depths.Error());
        }

        records_ = records.Value();
        order_ = order.Value();
        depths_ = depths.Value();
        return Result<void>::Success();
    }

    ReleasePool(frame.retired);
    auto records = radia_lighting::CreateRawBuffer(
        graph, uint64{inputs_.poolPages} * layout::VirtualShadowRecordWords, RecordsLabel);
    graphics::TextureDesc desc;
    desc.dimension = graphics::TextureDimension::Texture2DArray;
    desc.width = row * layout::VirtualShadowPageTexels;
    desc.height = GroupsFor(inputs_.poolPages, row) * layout::VirtualShadowPageTexels;
    desc.arraySize = layout::VirtualShadowPoolLayers;
    desc.format = graphics::PixelFormat::R32Uint;
    desc.usage = graphics::TextureUsage::Storage;
    auto depths = graph.CreateTexture(desc, DepthsLabel);
    if (!records || !depths) {
        return Result<void>::Failure(!records ? records.Error() : depths.Error());
    }

    records_ = records.Value();
    depths_ = depths.Value();
    order_ = GraphBuffer{};
    auto recordsExport = graph.ExportBuffer(records_, graphics::ResourceAccess::SrvCompute);
    if (!recordsExport) {
        return Result<void>::Failure(recordsExport.Error());
    }

    recordsHandle_ = recordsExport.Value();
    auto depthsExport = graph.ExportTexture(depths_, graphics::ResourceAccess::SrvCompute);
    if (!depthsExport) {
        return Result<void>::Failure(depthsExport.Error());
    }

    depthsHandle_ = depthsExport.Value();
    poolPages_ = inputs_.poolPages;
    return Result<void>::Success();
}

Result<void> VirtualShadowPagesGpu::ImportPreviousTable(const SceneGpuFrame& frame) noexcept {
    // 건너뛴 프레임이 있으면 그 사이에 빛과 물체가 얼마나 움직였는지 모른다.
    if (reset_ || inputs_.frame != lastFrame_ + 1 ||
        !IsReadyResource(frame.handles, tableHandle_)) {
        return Result<void>::Success();
    }

    auto table =
        frame.graph.ImportBuffer(tableHandle_, virtual_shadow_pages_gpu::PreviousTableLabel);
    if (!table) {
        return Result<void>::Failure(table.Error());
    }

    radia_lighting::GraphViews views(frame.graph);
    const GraphBufferView pages = views.Read(table.Value());
    if (auto made = views.Status(); !made) {
        return made;
    }

    previous_ = VirtualShadowReads{pages, depths_};
    return Result<void>::Success();
}

Result<void> VirtualShadowPagesGpu::BeginFrame(const SceneGpuFrame& frame,
                                               const VirtualShadowPagesInputs& inputs) noexcept {
    using namespace virtual_shadow_pages_gpu;
    if (!IsOpen() || inputs.maps == nullptr || inputs.maps->Maps().IsEmpty() ||
        inputs.scans == nullptr || !inputs.scans->ready || inputs.viewCount == 0 ||
        inputs.poolPages < VirtualShadowMinPages || inputs.poolPages > VirtualShadowMaxPages) {
        Log::Error(LogRenderer,
                   "Virtual shadow pages cannot run: shaders open {Open}, {Views} views, {Pages} "
                   "pool pages",
                   IsOpen(), inputs.viewCount, inputs.poolPages);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    FrameCounter.Set(inputs.frame);
    InvalidationCounter.Set(static_cast<int64>(inputs.invalidations.Size()));
    // 맵을 옮기는 표는 바로 앞 목록에서 잰 것이다. 건너뛴 목록이 있으면 지난 페이지를 옮길 수 없다.
    reset_ = !complete_ || inputs.poolPages != poolPages_ ||
             inputs.maps->Serial() != lastSerial_ + 1 ||
             !IsReadyResource(frame.handles, recordsHandle_) ||
             !IsReadyResource(frame.handles, orderHandle_) ||
             !IsReadyResource(frame.handles, depthsHandle_) ||
             !IsReadyResource(frame.handles, redraw_.Handle());
    complete_ = false;
    step_ = Step::Idle;
    inputs_ = inputs;
    runIndex_ = 0;
    run_ = Run{};
    previous_ = VirtualShadowReads{};
    if (auto prepared = PreparePool(frame); !prepared) {
        return prepared;
    }

    if (auto planned = redraw_.BeginFrame(frame, inputs.poolPages, inputs.frame, reset_);
        !planned) {
        return planned;
    }

    if (auto opened = hzb_.BeginFrame(frame, inputs.poolPages, inputs.occlusion); !opened) {
        return opened;
    }

    if (auto imported = ImportPreviousTable(frame); !imported) {
        return imported;
    }

    RenderGraph& graph = frame.graph;
    auto board = board_.Create(graph, BoardWidth, inputs.viewCount, ClearBoardPassName);
    if (!board) {
        return Result<void>::Failure(board.Error());
    }

    boardView_ = board.Value();
    const VirtualShadowMapList& maps = *inputs.maps;
    auto blocks = engine_compute::UploadRawBuffer(graph, engine_compute::BytesOf(maps.Blocks()),
                                                  "VirtualShadowBlocks");
    auto remaps = UploadRemaps(graph, maps.Remaps());
    auto table = radia_lighting::CreateRawBuffer(
        graph,
        uint64{maps.Blocks().Size()} * layout::VirtualShadowBlockCells +
            uint64{maps.Maps().Size()} * layout::VirtualShadowMapWords,
        TableLabel);
    if (!blocks || !remaps || !table) {
        return Result<void>::Failure(!blocks   ? blocks.Error()
                                     : !remaps ? remaps.Error()
                                               : table.Error());
    }

    blocks_ = blocks.Value();
    remaps_ = remaps.Value();
    table_ = table.Value();
    radia_lighting::GraphViews views(graph);
    const GraphBufferView cleared[] = {views.Write(table_)};
    if (auto made = views.Status(); !made) {
        return made;
    }

    runs_.BeginFrame(inputs.viewCount, inputs.maxPageAge);
    step_ = Step::Frame;
    return engine_compute::AddRawClear(graph, cleared, 0, ClearTablePassName,
                                       "Virtual shadow page table");
}

Result<VirtualShadowPageBuffers>
VirtualShadowPagesGpu::BeginView(const SceneGpuFrame& frame, uint32 view,
                                 const VirtualShadowScreen& screen) noexcept {
    using namespace virtual_shadow_pages_gpu;
    using Out = Result<VirtualShadowPageBuffers>;
    if (step_ != Step::Frame || runIndex_ >= inputs_.viewCount) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    RenderGraph& graph = frame.graph;
    const uint64 cells = uint64{inputs_.maps->Blocks().Size()} * layout::VirtualShadowBlockCells;
    auto maps = UploadMaps(graph, *inputs_.maps, screen);
    auto requests = radia_lighting::CreateRawBuffer(graph, cells, "VirtualShadowRequests");
    auto flags =
        radia_lighting::CreateRawBuffer(graph, inputs_.maps->FlagWords(), "VirtualShadowFlags");
    auto state = radia_lighting::CreateRawBuffer(graph, layout::VirtualShadowStateWords,
                                                 "VirtualShadowState", true);
    auto initPages =
        radia_lighting::CreateRawBuffer(graph, inputs_.poolPages, "VirtualShadowInitPages");
    if (!maps || !requests || !flags || !state || !initPages) {
        return Out::Failure(!maps       ? maps.Error()
                            : !requests ? requests.Error()
                            : !flags    ? flags.Error()
                            : !state    ? state.Error()
                                        : initPages.Error());
    }

    run_ = Run{};
    run_.view = view;
    run_.camera = screen.camera;
    graphics::BufferViewDesc mapsDesc;
    mapsDesc.kind = graphics::BufferViewKind::Raw;
    auto mapsView = graph.CreateBufferView(maps.Value(), mapsDesc);
    if (!mapsView) {
        return Out::Failure(mapsView.Error());
    }

    if (auto copied = CopyMaps(graph, maps.Value(), table_, cells * sizeof(uint32),
                               uint64{inputs_.maps->Maps().Size()} * layout::VirtualShadowMapWords *
                                   sizeof(uint32));
        !copied) {
        return Out::Failure(copied.Error());
    }

    run_.maps = mapsView.Value();
    run_.requests = requests.Value();
    run_.flags = flags.Value();
    run_.state = state.Value();
    run_.initPages = initPages.Value();
    radia_lighting::GraphViews views(graph);
    const GraphBufferView cleared[] = {views.Write(run_.requests), views.Write(run_.flags),
                                       views.Write(run_.state)};
    if (auto made = views.Status(); !made) {
        return Out::Failure(made.Error());
    }

    if (auto done = engine_compute::AddRawClear(graph, cleared, 0, ClearRunPassName,
                                                "Virtual shadow page requests");
        !done) {
        return Out::Failure(done.Error());
    }

    numbers_ = runs_.Next();
    step_ = Step::View;
    VirtualShadowPageBuffers buffers;
    buffers.maps = run_.maps;
    buffers.requests = run_.requests;
    buffers.flags = run_.flags;
    buffers.table = table_;
    buffers.records = records_;
    buffers.depths = depths_;
    buffers.redraw = &redraw_;
    buffers.hzb = hzb_.View();
    return Out::Success(buffers);
}

Result<void> VirtualShadowPagesGpu::RecordRun(const SceneGpuFrame& frame,
                                              Span<const VirtualShadowPageMark> marks,
                                              Span<const VirtualShadowCellMark> cells) noexcept {
    using namespace virtual_shadow_pages_gpu;
    RenderGraph& graph = frame.graph;
    const uint32 pages = inputs_.poolPages;
    const uint32 blocks = static_cast<uint32>(inputs_.maps->Blocks().Size());
    const uint32 pageGroups = GroupsFor(pages, PageGroupThreads);
    const uint32 pageCounts = pageGroups * layout::VirtualShadowGroupCount;
    // 두 등급과, 모두의 합을 받을 끝 칸이다.
    const uint32 requestCounts = 2 * blocks + 1;
    auto order = radia_lighting::CreateRawBuffer(
        graph, uint64{layout::VirtualShadowOrderPages} + pages, OrderLabel);
    auto markRows = UploadMarks(graph, marks, cells);
    const uint32 markCount = static_cast<uint32>(marks.Size() + cells.Size());
    const bool first = runIndex_ == 0;
    // 풀을 처음부터 다시 시작하거나 모두 다시 그리면 고를 것이 없다. 뒤 실행은 첫 실행이 이미 버린
    // 것을 이어받는다.
    const bool redraws = inputs_.redrawAll && !reset_;
    const Span<const VirtualShadowInvalidation> stale =
        first && !reset_ && !redraws ? inputs_.invalidations
                                     : Span<const VirtualShadowInvalidation>{};
    auto staleRows = UploadInvalidations(graph, stale, run_.camera);
    auto groupCounts = CreateUintBuffer(graph, pageCounts, "VirtualShadowPageCounts");
    auto blockCounts = CreateUintBuffer(graph, requestCounts, "VirtualShadowRequestCounts");
    auto* pageParameters = graph.AllocateParameters<VirtualShadowPageParameters>();
    auto* sortParameters = graph.AllocateParameters<VirtualShadowPageParameters>();
    auto* requestParameters = graph.AllocateParameters<VirtualShadowPageParameters>();
    if (!order || !markRows || !staleRows || !groupCounts || !blockCounts) {
        return Result<void>::Failure(!order         ? order.Error()
                                     : !markRows    ? markRows.Error()
                                     : !staleRows   ? staleRows.Error()
                                     : !groupCounts ? groupCounts.Error()
                                                    : blockCounts.Error());
    }

    if (pageParameters == nullptr || sortParameters == nullptr || requestParameters == nullptr) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    graphics::TextureViewDesc depthsDesc;
    depthsDesc.dimension = graphics::TextureViewDimension::Texture2DArray;
    depthsDesc.mipCount = 1;
    depthsDesc.access = graphics::ViewAccess::ReadWrite;
    auto depths = graph.CreateTextureView(depths_, depthsDesc);
    GraphBufferView previousOrder;
    radia_lighting::GraphViews views(graph);
    if (order_.IsNull()) {
        // 첫 실행은 지난 차례를 읽지 않는다. 묶을 자리만 채운다.
        auto empty =
            engine_compute::UploadRawBuffer(graph, Span<const uint8>{}, "VirtualShadowNoOrder");
        if (!empty) {
            return Result<void>::Failure(empty.Error());
        }

        previousOrder = empty.Value();
    } else {
        previousOrder = views.Read(order_);
    }

    if (!depths) {
        return Result<void>::Failure(depths.Error());
    }

    VirtualShadowPageParameters& shared = *pageParameters;
    shared.virtualShadowMaps.view = run_.maps;
    shared.virtualShadowBlocks.view = blocks_;
    shared.virtualShadowRemaps.view = remaps_;
    shared.virtualShadowMarks.view = markRows.Value();
    shared.virtualShadowInvalidations.view = staleRows.Value();
    shared.virtualShadowRedraw.view = redraw_.View();
    shared.virtualShadowPreviousOrder.view = previousOrder;
    shared.virtualShadowRecords.view = views.Write(records_);
    shared.virtualShadowOrder.view = views.Write(order.Value());
    shared.virtualShadowTable.view = views.Write(table_);
    shared.virtualShadowRequests.view = views.Write(run_.requests);
    shared.virtualShadowFlags.view = views.Write(run_.flags);
    shared.virtualShadowState.view = views.Write(run_.state);
    shared.virtualShadowInitPages.view = views.Write(run_.initPages);
    shared.virtualShadowDepths.view = depths.Value();
    shared.virtualShadowStats.view = boardView_;
    if (auto made = views.Status(); !made) {
        return made;
    }

    *sortParameters = shared;
    *requestParameters = shared;
    pageParameters->virtualShadowCounts.view = groupCounts.Value().write;
    requestParameters->virtualShadowCounts.view = blockCounts.Value().write;

    const uint32 flags = (first ? RunFirst : 0u) | (first && reset_ ? RunReset : 0u) |
                         (first && redraws ? RunRedraw : 0u) |
                         (first && hzb_.IsNew() ? RunResetHzb : 0u);
    VirtualShadowPageConstants constants{};
    constants.virtualShadowPool =
        shader::ShaderUint4{pages, VirtualShadowPoolRowPages(pages), blocks, markCount};
    constants.virtualShadowRun = shader::ShaderUint4{numbers_.run, numbers_.frameFirst,
                                                     numbers_.previousFrameFirst, numbers_.expired};
    constants.virtualShadowFrame = shader::ShaderUint4{
        run_.view, inputs_.frame, static_cast<uint32>(inputs_.maps->Remaps().Size()), flags};
    const VirtualShadowPageWindow lodWindow =
        VirtualShadowLodWindowOf(pages, inputs_.maps->Serial());
    constants.virtualShadowCache = shader::ShaderUint4{
        static_cast<uint32>(stale.Size()),
        static_cast<uint32>(inputs_.maps->Serial() % layout::VirtualShadowTurnCount),
        inputs_.polyteRevision,
        lodWindow.first | lodWindow.count << layout::VirtualShadowLodWindowCountShift};
    auto kept = graph.Arena().TryNew<VirtualShadowPageConstants>(constants);
    if (!kept) {
        return Result<void>::Failure(kept.Error());
    }

    Recorder recorder(frame, constants);
    if (markCount != 0) {
        recorder.Dispatch(shaders_.mark, pageParameters, MarkPassName,
                          WrapGroupCount(GroupsFor(markCount, SmallGroupThreads)));
    }

    if (!stale.IsEmpty()) {
        recorder.Dispatch(
            shaders_.invalidate, pageParameters, InvalidatePassName,
            WrapGroupCount(GroupsFor(static_cast<uint32>(stale.Size()), SmallGroupThreads)));
    }

    recorder.Dispatch(shaders_.update, pageParameters, UpdatePassName,
                      ComputeGroupCount{pageGroups, 1, 1});
    sortParameters->virtualShadowOffsets.view =
        recorder.Scan(*inputs_.scans, groupCounts.Value(), pageCounts, "VirtualShadowPageOffsets");
    recorder.Dispatch(shaders_.sort, sortParameters, SortPassName,
                      ComputeGroupCount{pageGroups, 1, 1});
    recorder.Dispatch(shaders_.count, requestParameters, CountPassName, WrapGroupCount(blocks));
    requestParameters->virtualShadowOffsets.view = recorder.Scan(
        *inputs_.scans, blockCounts.Value(), requestCounts, "VirtualShadowRequestOffsets");
    recorder.Dispatch(shaders_.allocate, requestParameters, AllocatePassName,
                      WrapGroupCount(blocks));
    recorder.Dispatch(shaders_.link, pageParameters, LinkPassName, WrapGroupCount(blocks));
    recorder.Dispatch(shaders_.prepare, pageParameters, PreparePassName,
                      ComputeGroupCount{GroupsFor(pages, SmallGroupThreads), 1, 1});
    recorder.Dispatch(shaders_.init, pageParameters, InitPassName, ComputeGroupCount{},
                      engine_compute::IndirectGroups{
                          run_.state, layout::VirtualShadowStateArguments * sizeof(uint32)});
    recorder.Dispatch(shaders_.stats, pageParameters, StatsPassName, ComputeGroupCount{1, 1, 1});
    order_ = order.Value();
    if (auto recorded = recorder.Status(); !recorded) {
        return recorded;
    }

    run_.parameters = pageParameters;
    run_.constants = kept.Value();
    return Result<void>::Success();
}

Result<void> VirtualShadowPagesGpu::FinishView(const SceneGpuFrame& frame,
                                               Span<const VirtualShadowPageMark> marks,
                                               Span<const VirtualShadowCellMark> cells) noexcept {
    if (step_ != Step::View) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    step_ = Step::Idle;
    if (auto recorded = RecordRun(frame, marks, cells); !recorded) {
        return recorded;
    }

    ++runIndex_;
    step_ = Step::Frame;
    return Result<void>::Success();
}

Result<void> VirtualShadowPagesGpu::BuildHzb(const SceneGpuFrame& frame, bool last) noexcept {
    if (step_ != Step::Frame || run_.parameters == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return hzb_.IsReady() ? hzb_.Build(frame, {run_.maps, records_, depths_, last})
                          : Result<void>::Success();
}

Result<void> VirtualShadowPagesGpu::MergeView(const SceneGpuFrame& frame) noexcept {
    using namespace virtual_shadow_pages_gpu;
    if (step_ != Step::Frame || run_.parameters == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Recorder recorder(frame, *run_.constants);
    recorder.Dispatch(shaders_.merge, run_.parameters, MergePassName, ComputeGroupCount{},
                      engine_compute::IndirectGroups{
                          run_.state, layout::VirtualShadowStateArguments * sizeof(uint32)});
    run_.parameters = nullptr;
    return recorder.Status();
}

Result<void> VirtualShadowPagesGpu::EndFrame(const SceneGpuFrame& frame) noexcept {
    using namespace virtual_shadow_pages_gpu;
    if (step_ != Step::Frame || runIndex_ != inputs_.viewCount) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    step_ = Step::Idle;
    RenderGraph& graph = frame.graph;
    auto order = graph.ExportBuffer(order_, graphics::ResourceAccess::SrvCompute);
    if (!order) {
        return Result<void>::Failure(order.Error());
    }

    HandBackResource(orderHandle_, frame.retired, OrderLabel);
    orderHandle_ = order.Value();
    auto table = graph.ExportBuffer(table_, graphics::ResourceAccess::SrvCompute);
    if (!table) {
        return Result<void>::Failure(table.Error());
    }

    HandBackResource(tableHandle_, frame.retired, TableLabel);
    tableHandle_ = table.Value();
    lastFrame_ = inputs_.frame;
    const StatsBoardInfo info{inputs_.viewCount, inputs_.poolPages, inputs_.frame,
                              inputs_.poolBias};
    if (auto exported = board_.Export(frame, info); !exported) {
        return exported;
    }

    lastSerial_ = inputs_.maps->Serial();
    complete_ = true;
    return Result<void>::Success();
}

} // namespace rocks::render
