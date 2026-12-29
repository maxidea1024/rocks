#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/FrameArena.h>
#include <Core/Result.h>
#include <RenderBase/RenderLane.h>
#include <RenderData/RenderIds.h>
#include <Renderer/SceneFramePacket.h>

namespace rocks::render {

// 게임 lane에서 장면 프레임을 렌더 lane에 보내는 객체다(Docs/Design/Renderer 41.6c절 RS14c — UI의
// LaneUiRenderer 짝). 장면 packet은 RenderSceneConnection::BuildFrame이 그 프레임 arena에 만든다.
// 같은 게임 프레임에서 장면 프레임을 UI 프레임보다 먼저 보내면(lane FIFO) UI가 이번 프레임 view
// 출력 대상(UI 렌더 타깃)을 읽는다.
//
// 사용 예(에디터 — 게임 lane, 프레임마다):
//   auto frame = scenes.BeginFrame();
//   RenderSceneFrame built;
//   connection.Update();
//   const bool ok = frame && connection.BuildFrame(frame.Value().Arena(), &ViewsOf, this, built) &&
//                   scenes.Submit(Move(frame.Value()), built.packets, built.removedScenes,
//                                 settings);
//   connection.Commit(ok);   // BuildFrame 실패면 frame을 Abandon한다
//   ui.DrawWindows(...);     // 장면 뒤에 UI
//
// 스레드: 게임 lane 전용이다. 수명: lane·laneRenderer는 이 객체보다 오래 산다.
class ROCKS_RENDERER_API LaneSceneRenderer {
public:
    // 확보한 장면 프레임 slot이다(이동 전용). Submit이나 Abandon으로 넘긴다.
    class Frame {
    public:
        Frame() noexcept = default;
        Frame(Frame&&) noexcept = default;
        Frame& operator=(Frame&&) noexcept = default;
        Frame(const Frame&) = delete;
        Frame& operator=(const Frame&) = delete;

        bool IsValid() const noexcept {
            return ticket_.IsValid() && arena_ != nullptr;
        }

        // 이 프레임 slot의 arena다(장면 packet·제거 목록을 여기에 만든다).
        FrameArena& Arena() const noexcept {
            return *arena_;
        }

        // 이 프레임의 lane 번호다(1부터 — EditorPickResult::frame과 같다). 호스트가 picking
        // 요청을 실은 프레임을 NoteEditorPickFrame에 알릴 때 쓴다.
        uint64 FrameNumber() const noexcept {
            return ticket_.FrameNumber();
        }

    private:
        friend class LaneSceneRenderer;

        FrameTicket ticket_;
        FrameArena* arena_ = nullptr;
    };

    LaneSceneRenderer(RenderLane& lane, SceneLaneRenderer& laneRenderer) noexcept;

    LaneSceneRenderer(const LaneSceneRenderer&) = delete;
    LaneSceneRenderer& operator=(const LaneSceneRenderer&) = delete;

    // 프레임 slot을 확보한다(빈 slot이 없으면 가장 오래된 slot의 GPU 완료를 기다린다). 오류:
    // RenderLane::BeginFrame의 오류.
    Result<Frame> BeginFrame() noexcept;

    // 장면 프레임을 보낸다. scenes·removedScenes는 frame.Arena() 안이어야 한다. 실패하면 slot을
    // 버리고 그 오류를 돌려준다(호출자는 연결 Commit(false)). 오류: 유효하지 않은 frame
    // InvalidArgument, RenderLane::SubmitFrame의 오류.
    Result<void> Submit(Frame&& frame, Span<const RendererFramePacket> scenes,
                        Span<const RenderSceneId> removedScenes,
                        const SceneFrameSettings& settings = {}) noexcept;

    // 보내지 않을 slot을 버린다.
    void Abandon(Frame&& frame) noexcept;

    // 렌더 lane이 다시 그려야 한다고 알린 view를 out 뒤에 붙이고 비운다(SceneLaneRenderer::
    // TakeViewsToRedraw). 바뀔 때만 그리는 view만 든다. 받은 쪽은 그 view를 다음 프레임에 싣는다.
    Result<void> TakeViewsToRedraw(Array<ViewId>& out) noexcept;

    // 바뀔 때만 그리는 view를 보내고 아직 그 알림을 기다리는가다. 참인 동안 호스트는 오래 쉬지 않고
    // TakeViewsToRedraw를 부른다. 장치를 잃었으면 거짓이다.
    bool IsWaitingForViews() const noexcept;

    uint64 FramesSubmitted() const noexcept {
        return framesSubmitted_;
    }

private:
    RenderLane& lane_;
    SceneLaneRenderer& laneRenderer_;
    uint64 framesSubmitted_ = 0;
    uint64 pausedFramesSubmitted_ = 0;
};

} // namespace rocks::render
