#pragma once

#include <Base/Types.h>
#include <Core/Result.h>

namespace rocks::ui {

class UiDrawBuffer;
class UiWindow;

// UiWindowSet 프레임 루프의 확장 지점이다(Docs/Design/UiToolkit 33.12절). 도구 부품(독의 떠 있는 창
// — ToolElements DockWindowController)이 루프를 고치지 않고 얹는다. 모든 hook은 UI 스레드에서
// 불리고 기본은 아무것도 하지 않는다. 등록한 listener는 UiWindowSet보다 먼저 사라지면 그 전에
// RemoveListener로 뗀다.
//
// 사용 예:
//   class Overlay final : public UiWindowSetListener {
//       void OnWindowFrame(UiWindow& window, bool visible) noexcept override { ... }
//   };
//   set.AddListener(overlay);
class UiWindowSetListener {
public:
    virtual ~UiWindowSetListener() = default;

    // 창을 집합에 더했다(서비스·테두리·표면을 만든 뒤).
    virtual void OnWindowAdded(UiWindow&) noexcept {
    }

    // Step의 맨 앞, 프레임 갱신 hook 바로 뒤에 불린다. 아직 창을 돌지 않으므로 창을 열거나 뺄 수
    // 있다(Docs/Design/UiToolkit 33.16절). 모달 프레임과 크기 조절 중 그리기에는 부르지 않는다.
    virtual void OnStepBegin() noexcept {
    }

    // 이 창의 배치가 끝났고 그리기 목록은 아직 만들지 않았다(크기 조절 중 그리기 포함, 최소화한
    // 창은 부르지 않는다). 창 안의 요소가 보일 텍스처를 배치된 크기로 여기서 buffer에 쌓으면 이
    // 창보다 먼저 그려진다. 다른 Application의 화면을 텍스처로 끼우는 데 쓴다(Strata의 게임 화면 —
    // GameViewportUi::RecordToTexture). 쌓은 pass는 이 창의 기록이 실패해도 남는다. 트리의 배치를
    // 바꾸지 않는다.
    //
    // 사용 예:
    //   void OnWindowArranged(UiWindow& window, UiDrawBuffer& buffer) noexcept override {
    //       if (Application::Find(*panel_) == &window.App()) {
    //           (void)viewport_.RecordToTexture(texture_, buffer);
    //       }
    //   }
    virtual void OnWindowArranged(UiWindow&, UiDrawBuffer&) noexcept {
    }

    // 그리기 목록이 쓰는 글리프와 아이콘을 방금 렌더러에 올렸다. 끼운 화면이 이미 이번 프레임에 그
    // 목록으로 그렸으면 이 올리기를 내용 변경으로 세지 않게 한다. 넘기지 않으면 다음 프레임에 그
    // 화면의 보관 표면을 한 번 더 그린다(Docs/Design/UiToolkit 53.10.8절). beforeUpload는 올리기 전
    // UiRenderer::TextureContentRevision()이다. 올린 것이 없으면 부르지 않는다.
    //
    // 사용 예:
    //   void OnTexturesUploaded(uint64 beforeUpload) noexcept override {
    //       viewport_.AdvanceTextureContentSeen(beforeUpload);
    //   }
    virtual void OnTexturesUploaded(uint64 /*beforeUpload*/) noexcept {
    }

    // 창의 프레임마다 불린다(입력·배치·표면 기록·영역 지도 게시 뒤, 그리기 목록 갱신 전 — 크기
    // 조절 중 실시간 그리기도 포함). visible이 거짓이면 이번 프레임은 그리지 않는다(최소화·크기
    // 0·닫기 요청).
    virtual void OnWindowFrame(UiWindow&, bool /*visible*/) noexcept {
    }

    // 주 창이 아닌 창을 닫을 이유가 따로 있는지다(OS 닫기 요청은 집합이 이미 본다). Step이 그
    // 차례의 프레임을 낸 뒤 묻는다.
    virtual bool ShouldCloseWindow(UiWindow&) noexcept {
        return false;
    }

    // 주 창이 아닌 창을 닫기 직전이다. 그 차례의 프레임은 이미 냈으므로 창 내용과 브러시를 여기서
    // 놓아도 된다. closeRequested는 OS 닫기 요청이 있었는지다(Run 끝에 남은 창은 거짓). 실패를
    // 돌려주면 Step은 닫기를 취소하고(닫기 요청을 지운다) Run 끝은 그 오류를 돌려준다.
    virtual Result<void> OnWindowClosing(UiWindow&, bool /*closeRequested*/) noexcept {
        return Result<void>::Success();
    }

    // 창을 집합에서 빼기 직전이다(창·Application이 아직 살아 있다 — 창에 건 콜백을 여기서 끊는다).
    virtual void OnWindowRemoved(UiWindow&) noexcept {
    }
};

} // namespace rocks::ui
