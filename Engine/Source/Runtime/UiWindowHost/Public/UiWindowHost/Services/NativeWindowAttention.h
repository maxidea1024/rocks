#pragma once

#include <PlatformWindow/Window.h>
#include <UiCore/WindowAttentionService.h>
#include <UiFramework/Window/WindowTitleBar.h>

namespace rocks::ui {

// 창 하나의 주의 서비스다(Docs/Design/UiToolkit 39.1절 — UE SWindow::FlashWindow·DrawAttention).
// 제목 막대 반짝임은 직접 그린 테두리의 WindowTitleBar(약한 참조)로, 작업 표시줄 주의는 OS 창으로
// 보낸다. 창 호스트가 Application::SetWindowAttentionService로 등록하고, 창을 부수기 전에
// Detach한다.
//
// 사용 예:
//   auto attention = SharedPtr<NativeWindowAttention>::TryMake(allocator, *window);
//   if (auto set = app.SetWindowAttentionService(attention.Value()); !set) { /* Warning */ }
//   attention.Value()->SetTitleBar(bar);   // Custom 테두리일 때
//   ...
//   attention.Value()->Detach();           // 창을 부수기 전
class ROCKS_UIWINDOWHOST_API NativeWindowAttention final : public WindowAttentionService {
public:
    explicit NativeWindowAttention(platform::Window& window) noexcept;

    // 반짝일 제목 막대다(없으면 FlashTitleBar가 NotFound).
    void SetTitleBar(const SharedPtr<WindowTitleBar>& bar) noexcept;
    // 창과의 연결을 끊는다. 그 뒤 두 호출은 NotReady다.
    void Detach() noexcept;

    Result<void> FlashTitleBar() noexcept override;
    Result<void> DrawAttention(WindowAttentionRequest request) noexcept override;

private:
    platform::Window* window_;
    WeakPtr<WindowTitleBar> titleBar_;
};

} // namespace rocks::ui
