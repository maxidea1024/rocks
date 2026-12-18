#pragma once

#include <EditorFramework/Rendering/SceneViewRegistry.h>
#include <EditorFramework/Rendering/ShellSceneTestFrame.h>

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/RenderLane.h>
#include <Renderer/LaneSceneRenderer.h>
#include <UiCore/Rendering/UiTexture.h>

namespace rocks::ui {

class LaneUiRenderer;

} // namespace rocks::ui

namespace rocks::render {

class SceneLaneRenderer;

} // namespace rocks::render

namespace rocks::editor {

// 시험 장면 id의 세션 칸이다(37.10절 2 — 렌더 장면 연결이 주는 세션과 겹치지 않는다).
inline constexpr uint64 ShellSceneTestSession = ~uint64{0};

// 셸 장면 렌더 서비스다(Docs/Design/RocksStrata 37장 STD191·STD199·STD202, 37.10절 2). 셸 렌더
// lane의 장면 렌더러로 장면 프레임을 보내고, viewport가 그릴 렌더 타깃(UI 렌더 타깃 — UI가 같은
// id를 이미지로 그린다)을 만든다. 프레임은 창 집합의 그리기 앞 갱신(UiToolkit 33.22절)에서
// Frame()이 보낸다 — UI 프레임보다 먼저 lane에 가므로 UI는 이번 프레임 장면을 그린다. ST9b1에는
// 렌더 장면 연결이 없어 시험 입구(SubmitTestFrame)만 장면을 보낸다(연결·view 공급은 ST9b3·ST9b4).
//
// 사용 예(viewport — 셸 스레드):
//   auto target = scenes.CreateRenderTarget(width, height);
//   ...배치 크기가 바뀌면 scenes.ResizeRenderTarget(target.Value(), w, h);
//   ...view를 채울 때마다 scenes.RenderTargetHandle(target.Value())를 다시 읽는다(STD200)
//   scenes.ReleaseRenderTarget(target.Value());   // 패널을 닫을 때(view 토큰을 놓은 뒤)
//
// 스레드: 셸 스레드(창 집합 Step을 부르는 게임 lane) 전용이다. 수명: lane·장면 렌더러·UI 렌더러는
// 이 객체보다 오래 산다. 셸은 패널·레벨·Tryout보다 먼저 만들고 나중에, lane Shutdown 전에 부순다
// (STD201). 프레임 함수(Frame) 밖에서만 자원을 놓는다.
class ROCKS_EDITORFRAMEWORK_API ShellSceneRendering {
public:
    ShellSceneRendering(Allocator& allocator, render::RenderLane& lane,
                        render::SceneLaneRenderer& laneRenderer, ui::LaneUiRenderer& ui) noexcept;
    // 남은 렌더 타깃은 수를 Warning 한 줄로 남기고 놓는다.
    ~ShellSceneRendering() noexcept;

    ShellSceneRendering(const ShellSceneRendering&) = delete;
    ShellSceneRendering& operator=(const ShellSceneRendering&) = delete;

    // viewport 렌더 타깃(UI 렌더 타깃, Rgba8Srgb·샘플 Image — 장면 표시 형식 RGBA8 sRGB)을 만든다.
    // 크기는 물리 픽셀이다(STD198). 오류: 크기 0 InvalidArgument, UI 렌더러 CreateTexture의 오류.
    Result<ui::UiTextureId> CreateRenderTarget(uint32 width, uint32 height) noexcept;

    // 크기를 바꾼다(id는 그대로, 렌더 handle은 새것 — 이미 보낸 프레임은 옛 handle을 쓴다). 오류:
    // 이 서비스가 만들지 않은 id·크기 0 InvalidArgument, UI 렌더러 ResizeRenderTarget의 오류.
    Result<void> ResizeRenderTarget(ui::UiTextureId target, uint32 width, uint32 height) noexcept;

    // 렌더 타깃을 놓는다(모르는 id는 무동작). 그 id를 그리던 UI 프레임은 lane 규칙대로 GPU 완료
    // 뒤 회수된다.
    void ReleaseRenderTarget(ui::UiTextureId target) noexcept;

    // 렌더 타깃의 지금 렌더 handle이다(view 출력 대상 — ResizeRenderTarget 뒤 바뀐다). 모르는 id는
    // 빈 handle이다.
    render::RenderHandle RenderTargetHandle(ui::UiTextureId target) const noexcept;

    usize LiveRenderTargets() const noexcept {
        return targets_.Size();
    }

    // 렌더 타깃을 읽는다(그 앞에 보낸 장면·UI 프레임이 끝난 뒤의 픽셀 — lane 마커를 기다린다,
    // 결정적). rgba는 위에서 아래로 width × height × 4 byte다. viewport 화면 찍기와 self-test가
    // 쓴다. 오류: 이 서비스가 만들지 않은 id InvalidArgument, UI 렌더러
    // RequestCapture·WaitCapture·TakeCapture의 오류.
    Result<void> CaptureRenderTarget(ui::UiTextureId target, Array<uint8>& rgba) noexcept;

    // 장면 프레임을 보낸다(그리기 앞 갱신 — UiWindowSet::SetPreDrawUpdate). 보낼 것이 없으면 프레임
    // slot을 잡지 않는다(STD202 — GPU 완료를 기다리지 않는다). 실패는 원인 Error 뒤 그 프레임을
    // 버린다(대기한 시험 프레임도 버린다).
    void Frame() noexcept;

    // 시험 프레임을 다음 Frame()에 보낸다(self-test 전용 입구 — 37.10절 2). 시험 장면 하나·view
    // 하나로 target 전체에 그린다. 오류: 이 서비스가 만들지 않은 target InvalidArgument, 이미
    // 대기 중 Busy.
    Result<void> SubmitTestFrame(const ShellSceneTestFrame& frame) noexcept;

    // 다음 Frame()이 시험 장면을 렌더러에서 뺀다. 대기한 시험 프레임은 보내지 않는다. 시험 장면이
    // 렌더러에 들어간 적이 없으면 뺄 것이 없다(무동작).
    void RemoveTestScene() noexcept;

    // 보낸 장면 프레임 수다.
    uint64 FramesSubmitted() const noexcept {
        return framesSubmitted_;
    }

    // view 등록부다(37.12절 2 — viewport 패널이 World에 공급자를 건다).
    SceneViewRegistry& Views() noexcept {
        return views_;
    }

    const SceneViewRegistry& Views() const noexcept {
        return views_;
    }

    // 렌더 장면 연결이 있는가다(STD193 — 없으면 viewport가 안내 글을 그린다). 연결은 ST9b4가
    // 만든다(그 전에는 늘 거짓).
    bool IsSceneConnected() const noexcept {
        return false;
    }

private:
    bool IsOwnTarget(ui::UiTextureId target) const noexcept;
    Result<void> SubmitPending() noexcept;

    render::LaneSceneRenderer scenes_;
    ui::LaneUiRenderer& ui_;
    // 이 서비스가 만든 렌더 타깃이다(만든 순서).
    Array<ui::UiTextureId> targets_;
    SceneViewRegistry views_;
    ShellSceneTestFrame testFrame_{};
    bool testFramePending_ = false;
    bool testRemovePending_ = false;
    // 시험 장면이 렌더러에 들어가 있다(보낸 뒤·빼기 전).
    bool testSceneLive_ = false;
    uint64 framesSubmitted_ = 0;
};

} // namespace rocks::editor
