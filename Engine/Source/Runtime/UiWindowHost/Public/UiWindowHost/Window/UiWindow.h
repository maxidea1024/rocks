#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/SlotArray.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <Localization/Text.h>
#include <PlatformWindow/Window.h>
#include <UiCore/OsFileDragOperation.h>
#include <UiCore/DrawBatch.h>
#include <UiCore/Rendering/UiRenderer.h>
#include <UiCore/Rendering/SurfaceRecorder.h>
#include <UiFramework/Application/InputAdapter.h>
#include <UiFramework/Statistics/UiStatisticsPublisher.h>
#include <UiFramework/Text/TextKeyViewer.h>
#include <UiFramework/Window/WindowChrome.h>
#include <UiWindowHost/Services/DesktopScreenColor.h>
#include <UiWindowHost/Services/NativeWindowAttention.h>
#include <UiWindowHost/Services/SystemLinkService.h>
#include <UiWindowHost/Services/WindowAccessibility.h>
#include <UiWindowHost/Services/WindowCursor.h>
#include <UiWindowHost/Services/WindowTextInput.h>
#include <UiWindowHost/Window/FrameStats.h>
#include <UiWindowHost/Window/HeldPresses.h>

namespace rocks::ui {

class UiWindowChildService;
class UiWindowModalService;
class UiWindowSystemModalService;
class UiWindowSet;

// OS 창 하나와 그 UI 상태다(Docs/Design/UiToolkit 33.5절 — UE SWindow와 그 FGenericWindow 연결).
// 창마다 ui::Application·입력 어댑터·입력 큐·그리기 목록·창 표면을 갖고, 창 서비스(텍스트 입력·
// 커서·화면 색·링크 — 33.3절)와 팝업 허용 영역(창 모니터의 작업 영역)을 단다. 창이
// WindowFrame::Custom이면 직접 그린 테두리(WindowChrome)가 루트다. UiWindowSet::Add가 만들고
// 소유한다(이 객체의 주소는 창이 있는 동안 바뀌지 않는다).
//
// 소멸 순서: 크기 조절 콜백·팝업 공급자를 끊고 → 서비스 Detach → Application 루트 떼기·종료(미룬
// 해체 — 21.4절) → 창 표면 파괴(그 창의 프레임을 모두 처리한 뒤) → native 창.
//
// 사용 예(UiWindowSetListener 안에서):
//   void OnWindowFrame(UiWindow& window, bool visible) noexcept override {
//       const float scale = window.NativeWindow().DpiScale();
//   }
class ROCKS_UIWINDOWHOST_API UiWindow {
public:
    // content는 창 내용이다(Custom 테두리면 그 안에, 아니면 루트로 둔다). renderer는 이 창보다
    // 오래 살아야 한다.
    UiWindow(Allocator& allocator, UiRenderer& renderer, UniquePtr<platform::Window> window,
             const SharedPtr<Element>& content) noexcept;
    ~UiWindow() noexcept;

    UiWindow(const UiWindow&) = delete;
    UiWindow& operator=(const UiWindow&) = delete;

    platform::Window& NativeWindow() noexcept {
        return *window_;
    }

    const platform::Window& NativeWindow() const noexcept {
        return *window_;
    }

    Application& App() noexcept {
        return app_;
    }

    const SharedPtr<Element>& Content() const noexcept {
        return content_;
    }

    // 창 제목이다(UiWindowSet::Add — 무효면 OS 제목을 건드리지 않는다).
    const Text& Title() const noexcept {
        return title_;
    }

    // 마지막 프레임의 UI 통계다(Docs/Design/UiToolkit 53.10.4절 — 최소화한 창은 한 일이 0이다).
    const UiFrameStatistics& Statistics() const noexcept {
        return statistics_.Statistics();
    }

    // 집합의 첫 창(주 창)이다. 주 창이 닫히면 UiWindowSet::Run이 끝난다.
    bool IsPrimary() const noexcept {
        return primary_;
    }

private:
    friend class UiWindowSet;

    UiRenderer& renderer_;
    UniquePtr<platform::Window> window_;
    SharedPtr<Element> content_;
    // 직접 그린 창 테두리다(창이 WindowFrame::Custom일 때만 — 루트가 된다).
    SharedPtr<WindowChrome> chrome_;
    Application app_;
    // 키 보기 전처리기다(UiWindowSet::SetTextKeyViewer — 없으면 null). app_ 뒤에 두어 먼저 버린다.
    UniquePtr<TextKeyViewer> textKeyViewer_;
    InputAdapter adapter_;
    input::InputQueue queue_;
    // 모달 프레임 동안 막힌 이 창의 창 상태 이벤트다(Docs/Design/UiToolkit 33.17절 — 다음 Step
    // 갱신이 대기 입력보다 먼저 넣는다).
    Array<input::InputEvent> held_;
    // 정지 중에 버린 누름이다(UiWindowSet::HoldFrames).
    HeldPresses heldPresses_;
    Array<uint8> consumed_;
    DrawBatch batch_;
    SurfaceRecorder surfaces_;
    uint64 frameNumber_ = 0;
    UiWindowSurfaceId surface_{};
    uint64 batchRevision_ = 0;
    // 마지막으로 그린 batch의 창 크기와 그때 아이콘 atlas revision이다(CaptureWindow가 batch가 지금
    // 창·atlas와 맞는지 본다 — 크기 조절 전이거나 atlas가 비워졌으면 NotReady).
    uint32 presentedWidth_ = 0;
    uint32 presentedHeight_ = 0;
    uint64 presentedIconsRevision_ = 0;
    // 그 batch를 만들 때의 글리프 텍스처 revision이다(FontText::ResourceRevision — 비운 뒤면
    // NotReady).
    uint64 presentedFontRevision_ = 0;
    bool presented_ = false;
    bool primary_ = false;
    // 창 제목과 그것을 마지막으로 푼 호스트 문맥 revision이다(다르면 Step이 다시 풀어 OS에 넘긴다 —
    // Docs/Design/Localization 9.2b절 LZ2b5). 마지막으로 OS에 넘긴 글자와 같으면 다시 넘기지 않는다
    // (모달 창은 만들 때의 제목으로 미리 채운다). 플랫폼이 OS 제목이 없다고 답하면(Unsupported)
    // 다시 넘기지 않는다.
    Text title_;
    uint64 titleRevision_ = NotAppliedTextRevision;
    String shownTitle_;
    bool titleUnsupported_ = false;
    // 집합 안 자리다(UiWindowSet::Remove).
    SlotHandle slot_{};
    // 창에 마지막으로 게시한 영역 지도다(바뀐 때만 다시 게시한다).
    input::WindowRegionMap regions_;
    // 크기 조절 modal 루프 안의 실시간 그리기가 실패한 원인이다(다음 Step이 돌려준다). OS 파일
    // 드래그 중 바로 그리기의 실패도 여기에 둔다.
    ErrorCode liveResizeError_ = ErrorCode::None;
    // OS 파일 끌기 연산이다(Docs/Design/UiToolkit 33.13·36.10절 —
    // UiWindowSet::SetOsFileDragEnabled가 켰을 때만). 마지막 판정이 받아들임이었는지도 둔다(바뀌면
    // 바로 다시 그린다).
    SharedPtr<OsFileDragOperation> osFileDrag_;
    bool osFileDragOver_ = false;
    // OS 끌기 세션(Enter ~ Leave·Drop)이 이 창에 있는 동안이다 — 이 사이 앱 세션이 취소됐으면(입력
    // 끊김) Drop은 거부다. 없을 때 오는 Drop은 실시간 피드백 없는 드롭만 경로(WM_DROPFILES)다.
    bool osFileDragSession_ = false;
    // 끄는 중 마지막으로 바로 그린 루트 그리기 revision(하위 그리기 + 배치 계획)이다.
    uint64 osFileDragRendered_ = 0;
    // OS 끌기 처리기 콜백 안이다(그 동안의 Remove는 removePending_으로 미룬다).
    bool osFileDragDispatching_ = false;
    bool removePending_ = false;
    // 이 창이 마지막으로 그렸을 때의 거리장 반영 횟수다(UiWindowSet::fontCommitSerial_).
    uint64 fontSerialPainted_ = 0;
    // 이 창이 마지막으로 본 UI 렌더러 텍스처 내용 revision이다(Docs/Design/UiToolkit 41.18절).
    uint64 textureContentSeen_ = 0;
    // 이 창이 마지막으로 그렸을 때의 UiRenderer::OutputRevision이다(색각 설정이 바뀌면 다시
    // 그린다).
    uint64 outputRevisionSeen_ = 0;
    // 창 서비스다(33.3절 — 만들지 못한 서비스는 비어 있고 그 기능이 꺼진다).
    SharedPtr<WindowTextInput> textInput_;
    SharedPtr<WindowCursor> cursor_;
    SharedPtr<DesktopScreenColor> screenColor_;
    SharedPtr<SystemLinkService> links_;
    SharedPtr<NativeWindowAttention> attention_;
    SharedPtr<WindowAccessibility> accessibility_;
    // 이 창이 owner인 모달 창 서비스다(41.3절 — UiWindowSet::Add가 단다).
    SharedPtr<UiWindowModalService> modal_;
    // 이 창이 여는 자식 창 서비스다(33.27절 — UiWindowSet::Add가 단다).
    SharedPtr<UiWindowChildService> child_;
    // 이 창이 owner인 시스템 모달 서비스다(RocksStrata 23장 STD59 — UiWindowSet::Add가 단다).
    SharedPtr<UiWindowSystemModalService> systemModal_;
    // 모달에 막혀 입력을 정리했다(풀리면 기억한 초점을 되돌린다 — 41.3절).
    bool modalBlocked_ = false;
    WeakPtr<Element> focusBeforeModal_;
    // 직전 Step에 OS 창이 활성이었다(막힌 창이 활성이 되면 모달을 앞으로 가져온다).
    bool wasActive_ = false;
    // UiWindowSet::Update가 이 창을 갱신하는 중이다(그 안의 입력 콜백이 PumpModalFrame을 부르면 이
    // 창은 다시 갱신하지 않는다 — 바깥 갱신이 쓰는 큐·소비 표를 비우지 않게, 33.17절).
    bool updating_ = false;
    // --frame-stats 단계별 시간이다(제출은 모든 창을 한 번에 하므로 UiWindowSet이 센다).
    FrameStats stats_;
    // 로그에서 창을 가르는 번호다(만든 순서 — 0은 주 창).
    uint32 statsIndex_ = 0;
    UiStatisticsPublisher statistics_;
};

} // namespace rocks::ui
