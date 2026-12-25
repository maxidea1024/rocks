#pragma once

namespace rocks {

class DebugTextBatch;
class GameplayDebuggerReport;
class LineBatcher;

namespace detail {

// 보고서의 도형을 out에 그린다(Docs/Design/GameplayDebugger 3.1절). 모양과 변의 수는 UE
// FGameplayDebuggerShape::Draw와 같다.
ROCKS_GAMEPLAYDEBUGGER_API void DrawShapes(const GameplayDebuggerReport& report,
                                           LineBatcher& out) noexcept;

// 줄과 월드 글자를 out 끝에 옮긴다. 단 밖의 줄도 단에 넣는다. 그래서 긴 보고서가 화면 아래에서
// 잘리지 않고 다음 쪽으로 이어진다(2.2절).
ROCKS_GAMEPLAYDEBUGGER_API void AppendTexts(const DebugTextBatch& texts,
                                            DebugTextBatch& out) noexcept;

} // namespace detail
} // namespace rocks
