#pragma once

#include <Core/Delegate.h>
#include <Core/Optional.h>
#include <EditorFramework/Shell/TryoutShownView.h>

// 셸 Tryout이 도는지 알리는 곳이다(Docs/Design/RocksStrata 36장 36.3절 16 — UE
// UEditorEngine::IsPlaySessionInProgress). 셸이 구현해
// PanelContext::tryout·LevelEditorMenuContext로 준다. 패널·메뉴는 Tryout 중 꺼야 하는 동작(배치 —
// STD186)의 켜짐을 여기서 본다. 셸 수명 동안 살고 UI 스레드 전용이다.
//
// 사용 예:
//   const bool placing = context.tryout == nullptr || !context.tryout->IsTryoutInProgress();
namespace rocks::editor {

class ShellTryoutState {
public:
    virtual ~ShellTryoutState() = default;

    // Tryout 세션이 돌거나 시작 요청이 걸렸으면 참이다.
    virtual bool IsTryoutInProgress() const noexcept = 0;

    // 주 플레이어의 게임 화면이 보이는 그림이다. 게임이 돌지 않거나, 아직 그리지 않았거나, 조종을
    // 놓아 레벨 viewport가 게임 World를 보이면 빈 값이다(그때는
    // ShellExtensions::ActiveViewportTarget이다).
    virtual Optional<TryoutShownView> ShownView() const noexcept {
        return {};
    }

    // Tryout 세션이 있으면 참이다. 시작 요청만 걸려 기다리는 동안에는 거짓이다. 편집 World의 일을
    // 멈출지 정하는 쪽이 본다. 시작할 때 편집 World의 것을 받아 가므로 그 앞에 멈추면 안 된다. 기본
    // 구현은 IsTryoutInProgress와 같다.
    virtual bool IsTryoutRunning() const noexcept {
        return IsTryoutInProgress();
    }

    // IsTryoutInProgress가 바뀐 뒤 불리는 알림이다. 셸은 프레임 갱신 끝에 부른다. null이면 알리지
    // 않는 상태다(값을 시험이 직접 바꾸는 가짜 상태의 기본). 더한 쪽이 이 상태보다 먼저 뗀다.
    virtual MulticastDelegate<void()>* OnChanged() const noexcept {
        return nullptr;
    }
};

} // namespace rocks::editor
