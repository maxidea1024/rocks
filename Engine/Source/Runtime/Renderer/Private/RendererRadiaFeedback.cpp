#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Graphics/Device.h>
#include <RenderBase/RenderHandle.h>
#include <RenderGraph/GraphPassAccesses.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/RendererLog.h>

#include "OwnedBuffer.h"

// surface cache 되먹임의 판과 readback이다(Docs/Design/Renderer 37.5l절 3). 판은 AddScenePasses가
// 그리고 export한다. 다음 AddScenePasses가 요청하고, 그 뒤 프레임의 CollectSceneReadbacks가 읽어
// Radia 장면에 넘긴다.
namespace rocks::render {

namespace {

TraceScopeName RadiaFeedbackClearPassName("Renderer.RadiaFeedbackClear");

constexpr char RadiaFeedbackLabel[] = "RadiaFeedback";

} // namespace

Result<RadiaFeedbackBinding> RendererGpu::RadiaFeedbackFor(const SceneGpuFrame& frame,
                                                           RenderSceneId scene,
                                                           ViewId view) noexcept {
    using Out = Result<RadiaFeedbackBinding>;
    SceneBuffers* buffers = FindScene(scene);
    const uint32 tileSize = RadiaFeedbackTileSizeOf(renderer_->Radia().Settings());
    RadiaFeedbackBinding binding;
    binding.tileSize = buffers != nullptr ? tileSize : 0;
    // Radia를 쓰는 view들이 줄을 나눠 갖는다.
    IntVec2 tiles(1, 1);
    if (binding.tileSize != 0) {
        tiles = IntVec2(0, 0);
        for (const RenderViewResult& result : renderer_->Views()) {
            if (!ViewUsesRadia(result.view)) {
                continue;
            }

            const IntVec2 viewTiles = RadiaFeedbackTilesOf(result.view.renderSize, tileSize);
            if (result.view.id == view) {
                binding.firstRow = static_cast<uint32>(tiles.y);
            }

            tiles = IntVec2(math::Max(tiles.x, viewTiles.x), tiles.y + viewTiles.y);
        }

        binding.jitter = RadiaFeedbackJitter(frame.number, tileSize);
        if (buffers->radiaFeedbackFrame == frame.number) {
            binding.board = buffers->radiaFeedbackBoard;
            return Out::Success(binding);
        }
    }

    graphics::TextureDesc desc;
    desc.width = static_cast<uint32>(tiles.x) * RadiaFeedbackTexels;
    desc.height = static_cast<uint32>(tiles.y);
    desc.format = RadiaFeedbackFormat;
    desc.usage = graphics::TextureUsage::RenderTarget | graphics::TextureUsage::Storage;
    auto board = frame.graph.CreateTexture(desc, RadiaFeedbackLabel);
    if (!board) {
        return Out::Failure(board.Error());
    }

    GraphPassAccesses accesses(frame.graph);
    accesses.RenderTarget(board.Value(), GraphLoadAction::Clear, graphics::ClearColor{});
    auto cleared =
        frame.graph.AddPass(RadiaFeedbackClearPassName, GraphPassKind::Raster, GraphPassFlags::None,
                            accesses, [](GraphPassContext&) noexcept {});
    if (!cleared) {
        return Out::Failure(cleared.Error());
    }

    binding.board = board.Value();
    if (binding.tileSize == 0) {
        // 셰이더가 묶는 자리만 채운다. 적지 않고 읽지도 않는다.
        return Out::Success(binding);
    }

    auto exported = frame.graph.ExportTexture(board.Value(), graphics::ResourceAccess::CopySource);
    if (!exported) {
        return Out::Failure(exported.Error());
    }

    buffers->latestRadiaFeedback = exported.Value();
    buffers->latestRadiaFeedbackBytes = usize{desc.width} * desc.height * 4;
    buffers->radiaFeedbackBoard = board.Value();
    buffers->radiaFeedbackFrame = frame.number;
    return Out::Success(binding);
}

void RendererGpu::CollectRadiaFeedback(graphics::Device& device, SceneBuffers& buffers,
                                       RenderSceneId scene) noexcept {
    RadiaFeedbackReadback& state = buffers.radiaFeedback;
    RadiaScene* radia = renderer_->Radia().FindScene(scene);
    while (state.ring.pending > 0) {
        const graphics::ReadbackHandle handle = state.ring.Oldest();
        Array<uint8>& bytes = buffers.radiaFeedbackBytes;
        Result<void> sized = bytes.TryResize(state.OldestBytes());
        const Result<bool> read =
            sized ? device.TryReadback(handle, Span<uint8>(bytes.Data(), bytes.Size()))
                  : Result<bool>::Failure(sized.Error());
        if (read && !read.Value()) {
            return;
        }

        device.ReleaseReadback(handle);
        state.ring.PopOldest();
        Result<void> accepted =
            read ? Result<void>::Success() : Result<void>::Failure(read.Error());
        if (accepted && radia != nullptr) {
            accepted = radia->SetFeedback(bytes.View());
        }

        if (!accepted && !state.failureReported) {
            state.failureReported = true;
            Log::Error(LogRenderer,
                       "Radia surface cache feedback could not be read: {Error}; that frame "
                       "requests no high resolution pages",
                       ErrorCodeName(accepted.Error()));
        }
    }
}

void RendererGpu::RequestRadiaFeedback(graphics::Device& device, RenderHandleTable& handles,
                                       SceneBuffers& buffers,
                                       Array<RenderHandle>& retired) noexcept {
    const RenderHandle board = buffers.latestRadiaFeedback;
    if (board.IsNull()) {
        return;
    }

    RadiaFeedbackReadback& state = buffers.radiaFeedback;
    // 고리가 차면 이번 판은 건너뛴다. 다음 판이 거의 같은 페이지를 다시 적는다.
    if (!state.ring.Full()) {
        auto texture = handles.Texture(board);
        auto requested = texture ? device.RequestReadback(texture.Value())
                                 : Result<graphics::ReadbackRequest>::Failure(texture.Error());
        if (requested) {
            state.Push(requested.Value().handle, buffers.latestRadiaFeedbackBytes);
        } else if (!state.failureReported) {
            state.failureReported = true;
            Log::Error(LogRenderer,
                       "Radia surface cache feedback could not be requested: {Error}; the surface "
                       "cache keeps its low resolution pages",
                       ErrorCodeName(requested.Error()));
        }
    }

    // 요청 뒤 이번 프레임에 회수한다(복사가 먼저다).
    HandBackResource(buffers.latestRadiaFeedback, retired, RadiaFeedbackLabel);
}

void RendererGpu::ReleaseRadiaFeedback(graphics::Device& device, SceneBuffers& buffers,
                                       Array<RenderHandle>& retired) noexcept {
    ReadbackRing& ring = buffers.radiaFeedback.ring;
    while (ring.pending > 0) {
        device.ReleaseReadback(ring.Oldest());
        ring.PopOldest();
    }

    HandBackResource(buffers.latestRadiaFeedback, retired, RadiaFeedbackLabel);
}

} // namespace rocks::render
