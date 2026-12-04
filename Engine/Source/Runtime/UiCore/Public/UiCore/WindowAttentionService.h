#pragma once

#include <Base/Types.h>
#include <Core/Result.h>

namespace rocks::ui {

// 작업 표시줄 주의 끌기 요청이다(UE EWindowDrawAttentionRequestType — Docs/Design/UiToolkit
// 39.1절).
enum class WindowAttentionRequest : uint8 {
    // 창이 앞으로 올 때까지 작업 표시줄 단추를 깜박인다.
    UntilActivated,
    // 깜박임을 멈춘다.
    Stop
};

// 창 호스트가 주는 창 주의 서비스다(Docs/Design/UiToolkit 39.1절 — UE SWindow::FlashWindow·
// DrawAttention). UI 요소는 붙은 창을 모르므로 UiHostServices로 찾는다(UiFramework
// FlashWindow·DrawWindowAttention). 창 호스트(UiWindowHost UiWindow)가 창마다 단다.
//
// 스레드: 게임 lane에서만 부른다.
//
// 사용 예(창 호스트):
//   class HostAttention final : public WindowAttentionService {
//       Result<void> FlashTitleBar() noexcept override { return bar_ ? bar_->Flash() : ...; }
//       Result<void> DrawAttention(WindowAttentionRequest request) noexcept override { ... }
//   };
//   if (auto set = app.SetWindowAttentionService(service); !set) { /* Warning 로그 */ }
class WindowAttentionService {
public:
    virtual ~WindowAttentionService() noexcept = default;
    // 직접 그린 제목 막대를 1초 동안 반짝인다(UE SWindowTitleBar::Flash). 직접 그린 테두리가
    // 없으면 NotFound, 반짝일 수 없으면(Application 없음) NotReady다.
    virtual Result<void> FlashTitleBar() noexcept = 0;
    // OS 작업 표시줄로 주의를 끈다. 지원하지 않는 플랫폼은 Unsupported다.
    virtual Result<void> DrawAttention(WindowAttentionRequest request) noexcept = 0;
};

} // namespace rocks::ui
