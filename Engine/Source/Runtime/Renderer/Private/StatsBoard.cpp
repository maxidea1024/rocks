#include <Renderer/StatsBoard.h>

#include <Core/Diagnostics/Log.h>
#include <Graphics/Device.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/RendererLog.h>

#include "OwnedBuffer.h"
#include "RadiaLightingPasses.h"

namespace rocks::render {

StatsBoard::StatsBoard(Allocator& allocator, const char* name) noexcept
    : name_(name), words_(allocator) {
}

Result<GraphTextureView> StatsBoard::Create(RenderGraph& graph, uint32 width, uint32 height,
                                            TraceScopeName& clearPass) noexcept {
    using Out = Result<GraphTextureView>;
    graphics::TextureDesc desc;
    desc.width = width;
    desc.height = height;
    desc.format = graphics::PixelFormat::R32Uint;
    // 장치 readback은 렌더 타깃만 받는다.
    desc.usage = graphics::TextureUsage::RenderTarget | graphics::TextureUsage::Storage;
    auto texture = graph.CreateTexture(desc, name_);
    if (!texture) {
        return Out::Failure(texture.Error());
    }

    GraphPassAccesses accesses(graph);
    accesses.RenderTarget(texture.Value(), GraphLoadAction::Clear, graphics::ClearColor{});
    auto cleared = graph.AddPass(clearPass, GraphPassKind::Raster, GraphPassFlags::None, accesses,
                                 [](GraphPassContext&) noexcept {});
    if (!cleared) {
        return Out::Failure(cleared.Error());
    }

    texture_ = texture.Value();
    width_ = width;
    return radia_lighting::StorageView(graph, texture_);
}

Result<void> StatsBoard::Export(const SceneGpuFrame& frame, const StatsBoardInfo& info) noexcept {
    auto exported = frame.graph.ExportTexture(texture_, graphics::ResourceAccess::CopySource);
    if (!exported) {
        return Result<void>::Failure(exported.Error());
    }

    HandBackResource(handle_, frame.retired, name_);
    handle_ = exported.Value();
    info_ = info;
    bytes_ = usize{width_} * info.rows * sizeof(uint32);
    return Result<void>::Success();
}

void StatsBoard::ReportFailure(const char* what, ErrorCode error) noexcept {
    if (!readback_.failureReported) {
        readback_.failureReported = true;
        Log::Error(LogRenderer, "{Name} counts could not be {What}: {Error} (reported once)", name_,
                   what, ErrorCodeName(error));
    }
}

void StatsBoard::RequestReadback(const SceneGpuFrame& frame) noexcept {
    if (handle_.IsNull()) {
        return;
    }

    // 고리가 차면 이번 수는 건너뛴다.
    if (!readback_.ring.Full()) {
        auto texture = frame.handles.Texture(handle_);
        auto requested = texture ? frame.device.RequestReadback(texture.Value())
                                 : Result<graphics::ReadbackRequest>::Failure(texture.Error());
        if (requested) {
            pending_[readback_.ring.writeIndex] = info_;
            readback_.Push(requested.Value().handle, bytes_);
        } else {
            ReportFailure("requested", requested.Error());
        }
    }

    // 요청 뒤 이번 프레임에 회수한다(복사가 먼저다).
    HandBackResource(handle_, frame.retired, name_);
}

bool StatsBoard::TryRead(graphics::Device& device, StatsBoardInfo& info) noexcept {
    while (readback_.ring.pending > 0) {
        const graphics::ReadbackHandle handle = readback_.ring.Oldest();
        const usize bytes = readback_.OldestBytes();
        info = pending_[(readback_.ring.writeIndex + ReadbackRingSize - readback_.ring.pending) %
                        ReadbackRingSize];
        const Result<void> sized = words_.TryResize(bytes / sizeof(uint32));
        const Result<bool> read =
            sized ? device.TryReadback(handle,
                                       Span<uint8>(reinterpret_cast<uint8*>(words_.Data()), bytes))
                  : Result<bool>::Failure(sized.Error());
        if (read && !read.Value()) {
            return false;
        }

        device.ReleaseReadback(handle);
        readback_.ring.PopOldest();
        if (read) {
            return true;
        }

        ReportFailure("read", read.Error());
    }

    return false;
}

void StatsBoard::Release(graphics::Device& device, Array<RenderHandle>& retired) noexcept {
    while (readback_.ring.pending > 0) {
        device.ReleaseReadback(readback_.ring.Oldest());
        readback_.ring.PopOldest();
    }

    HandBackResource(handle_, retired, name_);
}

} // namespace rocks::render
