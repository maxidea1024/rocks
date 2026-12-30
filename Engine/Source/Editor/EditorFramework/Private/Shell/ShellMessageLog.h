#pragma once

#include <EditorFramework/Panels/PanelRegistry.h>

#include <Core/Result.h>

namespace rocks::editor {

class MessageLogRegistry;

// Message Log 패널을 등록한다(Docs/Design/ScriptRuntime/37-EI6f4d.ko.md 32.126절 d3-D5 — owner는
// EditorFramework, 열지 않는다, Window 메뉴 패널 목록에 든다). 닫힌 자리는 Output Log와 같은
// 뷰포트 아래 묶음이고, logs의 보이기 동작(Show·알림 링크)이 이 패널을 연다. 내용은
// context.messageLogs를 보는 MessageLogView다. logs는 등록부보다 오래 살고, 셸은 끝날 때
// logs.SetShowAction({})로 동작을 뗀다. 오류는 등록부·자리 선언 오류다(Error 로그).
Result<void> RegisterShellMessageLog(PanelRegistry& panels, MessageLogRegistry& logs) noexcept;

} // namespace rocks::editor
