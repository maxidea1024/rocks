#include <Renderer/LaneSceneRenderer.h>

#include <Renderer/SceneLaneRenderer.h>

// 게임 lane 장면 프레임 송신이다(Docs/Design/Renderer 41.6c절 RS14c).
namespace rocks::render {

namespace {

// 렌더 lane 프레임 함수다(packet의 lane 객체가 그린다).
void RenderLaneSceneFrame(RenderFrameContext& context, SceneFramePacket& packet) noexcept {
    if (packet.renderer != nullptr) {
        packet.renderer->Render(context, packet);
    }
}

} // namespace

LaneSceneRenderer::LaneSceneRenderer(RenderLane& lane, SceneLaneRenderer& laneRenderer) noexcept
    : lane_(lane), laneRenderer_(laneRenderer) {
}

Result<LaneSceneRenderer::Frame> LaneSceneRenderer::BeginFrame() noexcept {
    auto ticket = lane_.BeginFrame();
    if (!ticket) {
        return Result<Frame>::Failure(ticket.Error());
    }

    Frame frame;
    frame.arena_ = &lane_.Arena(ticket.Value());
    frame.ticket_ = Move(ticket.Value());
    return Result<Frame>::Success(Move(frame));
}

Result<void> LaneSceneRenderer::Submit(Frame&& frame, Span<const RendererFramePacket> scenes,
                                       Span<const RenderSceneId> removedScenes,
                                       const SceneFrameSettings& settings) noexcept {
    if (!frame.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    SceneFramePacket packet;
    packet.renderer = &laneRenderer_;
    packet.scenes = scenes;
    packet.removedScenes = removedScenes;
    packet.settings = settings;
    auto submitted = lane_.SubmitFrame(Move(frame.ticket_), Move(packet), &RenderLaneSceneFrame);
    if (!submitted) {
        if (frame.ticket_.IsValid()) {
            lane_.AbandonFrame(Move(frame.ticket_));
        }

        frame.arena_ = nullptr;
        return submitted;
    }

    frame.arena_ = nullptr;
    ++framesSubmitted_;
    return Result<void>::Success();
}

void LaneSceneRenderer::Abandon(Frame&& frame) noexcept {
    if (frame.ticket_.IsValid()) {
        lane_.AbandonFrame(Move(frame.ticket_));
    }

    frame.arena_ = nullptr;
}

} // namespace rocks::render
