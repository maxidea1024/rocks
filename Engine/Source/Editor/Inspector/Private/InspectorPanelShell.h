#pragma once

namespace rocks::editor {

class EditorCommands;
class EditorNotifications;
class LevelViewportKeys;
class ShellTryoutState;

// InspectorPanel이 컴포넌트를 편집할 때 쓰는 셸 부품이다(Docs/Design/RocksStrata 47.6절 — 패널
// 문맥에서 옮긴다). 모두 패널보다 오래 살고, 없을 수 있다(셸 밖 시험 패널).
struct InspectorPanelShell {
    // 명령 등록부다(null이면 Duplicate·Delete·Rename 키가 없다).
    const EditorCommands* commands = nullptr;
    // Tryout 상태다(null이면 Tryout이 없는 것으로 본다).
    const ShellTryoutState* tryout = nullptr;
    // 트리가 받지 않은 키를 레벨 viewport로 보내는 길이다.
    const LevelViewportKeys* levelKeys = nullptr;
    // 버튼 함수와 컴포넌트 복제의 실패를 보일 셸 알림이다(null이면 로그만).
    EditorNotifications* notifications = nullptr;
};

} // namespace rocks::editor
