#include <Renderer/PolytePageRequestsGpu.h>

#include "OwnedBuffer.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Graphics/Device.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/PolytePageStreaming.h>
#include <Renderer/RendererLog.h>
#include <Shared/PolyteLayout.h>

namespace rocks::render {

namespace {

TraceScopeName PolyteRequestClearPassName("Renderer.PolyteRequestClear");

constexpr char PolyteRequestBoardLabel[] = "PolytePageRequests";

} // namespace

PolytePageRequestsGpu::PolytePageRequestsGpu(Allocator& allocator) noexcept : words_(allocator) {
}

void PolytePageRequestsGpu::ReportFailure(const char* what, ErrorCode error) noexcept {
    if (readback_.failureReported) {
        return;
    }

    readback_.failureReported = true;
    Log::Error(LogRenderer,
               "Polyte page requests could not be {What}: {Error}; the pages of that frame are not "
               "loaded (reported once)",
               what, ErrorCodeName(error));
}

void PolytePageRequestsGpu::Collect(graphics::Device& device,
                                    PolytePageStreaming& streaming) noexcept {
    while (readback_.ring.pending > 0) {
        const graphics::ReadbackHandle handle = readback_.ring.Oldest();
        const usize bytes = readback_.OldestBytes();
        const Result<void> sized = words_.TryResize(bytes / sizeof(uint32));
        const Result<bool> read =
            sized ? device.TryReadback(handle,
                                       Span<uint8>(reinterpret_cast<uint8*>(words_.Data()), bytes))
                  : Result<bool>::Failure(sized.Error());
        if (read && !read.Value()) {
            return;
        }

        device.ReleaseReadback(handle);
        readback_.ring.PopOldest();
        if (!read) {
            ReportFailure("read", read.Error());
        } else if (auto accepted = streaming.SetRequests(words_.View()); !accepted) {
            ReportFailure("used", accepted.Error());
        }
    }
}

void PolytePageRequestsGpu::RequestReadback(const SceneGpuFrame& frame) noexcept {
    if (board_.IsNull()) {
        return;
    }

    // 고리가 차면 이번 판은 건너뛴다. 다음 판이 거의 같은 page를 다시 적는다.
    if (!readback_.ring.Full()) {
        auto texture = frame.handles.Texture(board_);
        auto requested = texture ? frame.device.RequestReadback(texture.Value())
                                 : Result<graphics::ReadbackRequest>::Failure(texture.Error());
        if (requested) {
            readback_.Push(requested.Value().handle, boardBytes_);
        } else {
            ReportFailure("requested", requested.Error());
        }
    }

    // 요청 뒤 이번 프레임에 회수한다(복사가 먼저다).
    HandBackResource(board_, frame.retired, PolyteRequestBoardLabel);
}

Result<PolytePageRequestBoard> PolytePageRequestsGpu::AddBoard(const SceneGpuFrame& frame,
                                                               uint32 count) noexcept {
    using Out = Result<PolytePageRequestBoard>;
    constexpr uint32 Width = polyte_layout::PolyteRequestWidth;
    RenderGraph& graph = frame.graph;
    // 장치가 담지 못하는 뒤 번호의 page는 요청하지 못한다(세로 16384면 page 1600만 개다).
    const uint32 rows =
        math::Min((count + Width - 1) / Width, frame.device.Caps().limits.textureSize2D);
    graphics::TextureDesc desc;
    desc.width = count != 0 ? Width : 1;
    desc.height = math::Max(rows, 1u);
    desc.format = graphics::PixelFormat::R32Uint;
    // 장치 readback은 렌더 타깃만 받는다.
    desc.usage = graphics::TextureUsage::RenderTarget | graphics::TextureUsage::Storage;
    auto board = graph.CreateTexture(desc, PolyteRequestBoardLabel);
    if (!board) {
        return Out::Failure(board.Error());
    }

    GraphPassAccesses accesses(graph);
    accesses.RenderTarget(board.Value(), GraphLoadAction::Clear, graphics::ClearColor{});
    auto cleared = graph.AddPass(PolyteRequestClearPassName, GraphPassKind::Raster,
                                 GraphPassFlags::None, accesses, [](GraphPassContext&) noexcept {});
    if (!cleared) {
        return Out::Failure(cleared.Error());
    }

    graphics::TextureViewDesc viewDesc;
    viewDesc.mipCount = 1;
    viewDesc.access = graphics::ViewAccess::ReadWrite;
    auto view = graph.CreateTextureView(board.Value(), viewDesc);
    if (!view) {
        return Out::Failure(view.Error());
    }

    if (count != 0) {
        auto exported = graph.ExportTexture(board.Value(), graphics::ResourceAccess::CopySource);
        if (!exported) {
            return Out::Failure(exported.Error());
        }

        HandBackResource(board_, frame.retired, PolyteRequestBoardLabel);
        board_ = exported.Value();
        boardBytes_ = usize{desc.width} * desc.height * sizeof(uint32);
    }

    return Out::Success(PolytePageRequestBoard{view.Value(), math::Min(count, rows * Width)});
}

void PolytePageRequestsGpu::Release(graphics::Device& device,
                                    Array<RenderHandle>& retired) noexcept {
    while (readback_.ring.pending > 0) {
        device.ReleaseReadback(readback_.ring.Oldest());
        readback_.ring.PopOldest();
    }

    HandBackResource(board_, retired, PolyteRequestBoardLabel);
}

} // namespace rocks::render
