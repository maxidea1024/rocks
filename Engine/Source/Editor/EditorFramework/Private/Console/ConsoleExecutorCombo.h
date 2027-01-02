#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>

namespace rocks::ui {

class ComboButton;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// 콘솔 입력 줄 앞의 실행기 콤보 "Cmd"를 만든다(UE SConsoleInputBox의
// GetCommandExecutorMenuContent). 상태 표시줄과 Output Log 탭이 함께 쓴다. 실행기는 하나라 고르면
// onPicked만 부른다(입력 상자로 초점을 옮기는 데 쓴다 — 비워도 된다). spacing은 아이콘과 글자
// 사이다. 오류: 할당·글자 셰이핑 오류.
//
// 사용 예:
//   auto combo = MakeConsoleExecutorCombo(allocator, shaper, 4.0f, Move(focusInput));
Result<SharedPtr<ui::ComboButton>> MakeConsoleExecutorCombo(Allocator& allocator,
                                                            const SharedPtr<ui::TextShaper>& shaper,
                                                            float spacing,
                                                            Delegate<void()>&& onPicked) noexcept;

} // namespace rocks::editor
