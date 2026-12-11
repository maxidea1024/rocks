#pragma once

#include <Core/Delegate.h>

namespace rocks::ui {
class UiWindow;
} // namespace rocks::ui

namespace rocks::editor {

class ShellLevels;
class ShellSaveContent;

// 나가기·프로젝트 바꾸기의 저장 물음 사슬이다(Docs/Design/RocksStrata 33.10절 10 ST8d2c — UE
// FMainFrameHandler::CanCloseEditor·FEditorFileUtils::SaveDirtyPackages). 레벨 물음
// (ShellLevels::ConfirmDiscard)을 먼저 하고 Save Content(ShellSaveContent::Confirm)를 거쳐 다음 할
// 일을 부른다. 어느 물음이든 Cancel이면 멈춘다.
//
// 사용 예(셸 RunWindows):
//   ShellExitPrompts exits(levels, &saveContent);
//   windows.SetCloseGuard(... exits.RequestExit() ...);
//   exits.AttachWindow(primary);
//
// 수명: 레벨·Save Content 물음은 이 객체보다 오래 산다. 주 창은 DetachWindow까지 산다. UI 스레드
// 전용이다.
class ShellExitPrompts final {
public:
    // 물음 답 뒤에 할 일이다.
    using Continuation = Delegate<void()>;

    // content가 null이면 에셋 패키지를 묻지 않는다(에셋 편집이 시작되지 않은 셸).
    ShellExitPrompts(ShellLevels& levels, ShellSaveContent* content) noexcept;

    ShellExitPrompts(const ShellExitPrompts&) = delete;
    ShellExitPrompts& operator=(const ShellExitPrompts&) = delete;

    // 다시 닫기를 요청할 주 창이다.
    void AttachWindow(ui::UiWindow& primary) noexcept {
        primary_ = &primary;
    }

    void DetachWindow() noexcept {
        primary_ = nullptr;
    }

    // 주 창 close guard다(UiWindowSet::SetCloseGuard). 확인 표지가 켜졌거나 물을 것(dirty 레벨·
    // dirty 에셋 패키지)이 없으면 참이다. 아니면 사슬을 열고 거짓이다 — 사슬이 끝나면 표지를 켜고
    // 주 창 닫기를 다시 요청한다.
    bool RequestExit() noexcept;

    // 사슬을 거쳐 next를 부른다(프로젝트 바꾸기·다시 띄우기). 어느 물음이든 취소하면 부르지
    // 않는다.
    void ConfirmDiscard(Continuation&& next) noexcept;

    // 확인 표지를 켠다: 다음 주 창 닫기에서 다시 묻지 않고 바뀐 것을 버린다(묻기를 이미 했다).
    void ConfirmExit() noexcept;

    bool IsExitConfirmed() const noexcept {
        return exitConfirmed_;
    }

private:
    ShellLevels& levels_;
    ShellSaveContent* content_;
    ui::UiWindow* primary_ = nullptr;
    // 레벨 물음 답을 기다리는 다음 할 일이다(Save Content로 넘긴다).
    Continuation pending_;
    bool exitConfirmed_ = false;
};

} // namespace rocks::editor
