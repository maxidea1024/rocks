#pragma once

#include <Core/Delegate.h>

namespace rocks::ui {
class UiWindow;
} // namespace rocks::ui

namespace rocks::editor {

class ShellAssetEditors;
class ShellLevels;
class ShellSaveContent;
class ShellUnsavedWork;

// 나가기·프로젝트 바꾸기의 저장 물음 사슬이다(Docs/Design/RocksStrata 33.10절 10 ST8d2c — UE
// FMainFrameHandler::CanCloseEditor·FEditorFileUtils::SaveDirtyPackages). 에셋 창의 적용하지 않은
// 값(ShellAssetEditors::ConfirmClose — 33.15절), 확장의 저장하지 않은 일(ShellUnsavedWork::Confirm
// — Docs/Design/Localization 7.10절), 레벨 물음(ShellLevels::ConfirmDiscard), Save
// Content(ShellSaveContent::Confirm) 순서로 묻고 다음 할 일을 부른다. 에셋 창이 먼저라 그때 적용한
// 값이 Save Content에 나온다. 어느 물음이든 Cancel이면 멈춘다.
//
// 사용 예(셸 RunWindows):
//   ShellExitPrompts exits(levels, &saveContent);
//   windows.SetCloseGuard(... exits.RequestExit() ...);
//   exits.AttachWindow(primary);
//   exits.SetAssetEditors(&assetEditors);   // 에셋 창 host가 떨어지기 전에 nullptr로 뗀다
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

    // 에셋 창 host다(null이면 뗀다 — 에셋 창을 묻지 않는다).
    void SetAssetEditors(ShellAssetEditors* editors) noexcept {
        assetEditors_ = editors;
    }

    // 확장의 저장하지 않은 일을 묻는 쪽이다(null이면 뗀다 — 묻지 않는다).
    void SetUnsavedWork(ShellUnsavedWork* work) noexcept {
        unsavedWork_ = work;
    }

    // 나갈 수 없는 일이 도는지 묻는 함수를 건다(조명 굽기 — Docs/Design/Ignis 14.16.7절). 참을
    // 돌려주면 RequestExit와 ConfirmDiscard가 아무것도 하지 않는다. 까닭은 그 함수가 알린다. 빈
    // delegate는 뗀다.
    void SetLeaveBlocker(Delegate<bool()>&& blocker) noexcept {
        leaveBlocker_ = Move(blocker);
    }

    // 주 창 close guard다(UiWindowSet::SetCloseGuard). 확인 표지가 켜졌거나 물을 것(에셋 창의
    // 적용하지 않은 값·확장의 저장하지 않은 일·dirty 레벨·dirty 에셋 패키지)이 없으면 참이다.
    // 아니면 사슬을 열고 거짓이다 — 사슬이 끝나면 표지를 켜고 주 창 닫기를 다시 요청한다.
    bool RequestExit() noexcept;

    // 사슬을 거쳐 next를 부른다(프로젝트 바꾸기·다시 띄우기). 어느 물음이든 취소하면 부르지
    // 않는다.
    void ConfirmDiscard(Continuation&& next) noexcept;

    // 저장 물음(레벨 → Save Content)만 거쳐 next를 부른다. 창을 닫지 않는 일이라 에셋 창의
    // 적용하지 않은 값은 묻지 않는다(폴더 저장 — ShellFolderSaving).
    void ConfirmSave(Continuation&& next) noexcept;

    // 확인 표지를 켠다: 다음 주 창 닫기에서 다시 묻지 않고 바뀐 것을 버린다(묻기를 이미 했다).
    void ConfirmExit() noexcept;

    bool IsExitConfirmed() const noexcept {
        return exitConfirmed_;
    }

private:
    bool IsPrompting() const noexcept;
    // 에셋 창 물음 다음 단계다: 확장의 저장하지 않은 일을 묻고 ConfirmSave로 넘긴다.
    void ConfirmUnsavedWork() noexcept;

    bool IsLeaveBlocked() noexcept {
        return leaveBlocker_.IsBound() && leaveBlocker_.Execute();
    }

    ShellLevels& levels_;
    ShellSaveContent* content_;
    ShellAssetEditors* assetEditors_ = nullptr;
    ShellUnsavedWork* unsavedWork_ = nullptr;
    ui::UiWindow* primary_ = nullptr;
    Delegate<bool()> leaveBlocker_;
    // 레벨 물음 답을 기다리는 다음 할 일이다(Save Content로 넘긴다).
    Continuation pending_;
    // 에셋 창과 저장하지 않은 일의 답을 기다리는 다음 할 일이다(ConfirmSave로 넘긴다).
    Continuation pendingDiscard_;
    bool exitConfirmed_ = false;
};

} // namespace rocks::editor
