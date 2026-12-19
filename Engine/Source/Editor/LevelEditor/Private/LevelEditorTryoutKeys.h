#pragma once

namespace rocks::ui {
struct KeyChord;
} // namespace rocks::ui

namespace rocks::editor {

class EditorCommands;
class ShellTryoutState;

// Tryout(UE PIE) 중에 chord가 Play World 명령에 묶여 있으면 true다(Docs/Design/RocksStrata
// 37장). Outliner와 레벨 viewport가 같은 규칙으로 키를 양보한다 — 진행 중인 Tryout을 멈추는
// 키(Escape 등)를 패널이 먼저 먹지 않게 한다.
//
// 예: if (LevelEditorYieldsToTryout(args_.tryout, args_.commands, chord)) { return false; }
//
// tryout·commands가 null이거나 Tryout이 진행 중이 아니거나 Play World 명령 묶음이 없으면
// false다. 두 포인터는 호출 동안만 쓴다.
[[nodiscard]] bool LevelEditorYieldsToTryout(const ShellTryoutState* tryout,
                                             const EditorCommands* commands,
                                             const ui::KeyChord& chord) noexcept;

} // namespace rocks::editor
