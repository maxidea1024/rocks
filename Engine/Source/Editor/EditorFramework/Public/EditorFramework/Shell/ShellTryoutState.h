#pragma once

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
};

} // namespace rocks::editor
